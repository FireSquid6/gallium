// Copyright 2023 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "third_party/blink/renderer/core/paint/image_painter.h"

#include "cc/paint/paint_op.h"
#include "cc/paint/paint_op_buffer_iterator.h"
#include "third_party/blink/renderer/core/html/html_image_element.h"
#include "third_party/blink/renderer/core/layout/layout_image.h"
#include "third_party/blink/renderer/core/layout/layout_view.h"
#include "third_party/blink/renderer/core/loader/resource/image_resource.h"
#include "third_party/blink/renderer/core/paint/paint_info.h"
#include "third_party/blink/renderer/core/testing/sim/sim_request.h"
#include "third_party/blink/renderer/core/testing/sim/sim_test.h"
#include "third_party/blink/renderer/platform/graphics/graphics_context.h"
#include "third_party/blink/renderer/platform/graphics/paint/drawing_display_item.h"
#include "third_party/blink/renderer/platform/graphics/paint/paint_controller.h"
#include "third_party/blink/renderer/platform/testing/unit_test_helpers.h"
#include "third_party/blink/renderer/platform/testing/url_test_helpers.h"

namespace blink {

namespace {

const cc::DrawImageRectOp* FirstDrawImageRectOp(const cc::PaintRecord& record) {
  for (const cc::PaintOp& op : record) {
    if (op.GetType() == cc::PaintOpType::kDrawImageRect) {
      const auto& image_op = static_cast<const cc::DrawImageRectOp&>(op);
      return &image_op;
    } else if (op.GetType() == cc::PaintOpType::kDrawRecord) {
      const auto& record_op = static_cast<const cc::DrawRecordOp&>(op);
      if (const auto* image_op = FirstDrawImageRectOp(record_op.record)) {
        return image_op;
      }
    }
  }
  return nullptr;
}

}  // namespace

class ImagePainterSimTest : public SimTest,
                            private ScopedMockOverlayScrollbars {};

TEST_F(ImagePainterSimTest, StaticDrawOnlyForFreshSelectedResource) {
  WebView().MainFrameViewWidget()->Resize(gfx::Size(800, 600));
  const KURL url("https://images.test/selected.jpg");
  WebURLResponse response(url);
  response.SetHttpStatusCode(200);
  response.SetType(network::mojom::FetchResponseType::kOpaque);
  response.SetMimeType("image/jpeg");
  url_test_helpers::RegisterMockedURLLoadWithCustomResponse(
      url, test::PlatformTestDataPath("exif-orientation-1-ul.jpg"), response);
  const KURL animation("https://images.test/animated.jpg");
  WebURLResponse animated(animation);
  animated.SetHttpStatusCode(200);
  animated.SetType(network::mojom::FetchResponseType::kOpaque);
  animated.SetMimeType("image/jpeg");
  url_test_helpers::RegisterMockedURLLoadWithCustomResponse(
      animation,
      test::PlatformTestDataPath("green-red-blue-yellow-animated.gif"),
      animated);
  SimRequest main("https://example.com/", "text/html");
  LoadURL("https://example.com/");
  main.Complete(R"HTML(
    <!doctype html>
    <base href="https://images.test/">
    <style>img { display:block }</style>
    <img id=direct src=selected.jpg>
    <img id=selected src=other.jpg srcset="selected.jpg 1x">
    <img id=scaled width=50 src=selected.jpg>
    <img id=alpha style="opacity:.5" src=selected.jpg>
    <img id=mask style="mask:linear-gradient(red,blue)" src=selected.jpg>
    <img id=hidden style="visibility:hidden" src=selected.jpg>
    <img id=filter style="filter:blur(1px)" src=selected.jpg>
    <img id=transform style="transform:rotate(5deg)" src=selected.jpg>
    <img id=round style="border-radius:10px" src=selected.jpg>
    <img id=animated src=animated.jpg>
    <img id=outside style="position:absolute;top:1000px" src=selected.jpg>
  )HTML");
  url_test_helpers::ServeAsynchronousRequests();
  GetDocument().View()->UpdateAllLifecyclePhasesForTest();

  auto& owner = *To<HTMLImageElement>(GetElementById("direct"));
  ASSERT_TRUE(owner.complete());
  ASSERT_TRUE(owner.CachedImage());
  ASSERT_TRUE(owner.CachedImage()->HasImage());
  EXPECT_FALSE(owner.CachedImage()->IsCorsSameOrigin());

  auto paint = [&](const char* id, PaintFlags flags = PaintFlag::kNoFlag,
                   PaintPhase phase = PaintPhase::kForeground,
                   bool printing = false) {
    SCOPED_TRACE(id);
    auto& element = *To<HTMLImageElement>(GetElementById(id));
    auto& layout = *To<LayoutImage>(element.GetLayoutObject());
    const auto& fragment = layout.FirstFragment();
    auto* persistent = MakeGarbageCollected<PaintControllerPersistentData>();
    int visits = 0;
    auto visit = [&](const ImagePainter::StaticDraw& draw) {
      EXPECT_EQ(&draw.document, &GetDocument());
      EXPECT_EQ(&draw.frame, GetDocument().GetFrame());
      EXPECT_EQ(&draw.element, &element);
      EXPECT_EQ(draw.resource.GetContent(), element.CachedImage());
      EXPECT_EQ(draw.resource.Url(), url);
      EXPECT_TRUE(draw.op.image.is_read_back_disallowed());
      EXPECT_EQ(draw.op.src, SkRect::MakeWH(100, 50));
      ++visits;
    };
    for (int pass = 0; pass < 2; ++pass) {
      PaintController controller(false, persistent);
      controller.UpdateCurrentPaintChunkProperties(
          fragment.HasLocalBorderBoxProperties() ? fragment.ContentsProperties()
                                                 : GetDocument()
                                                       .GetLayoutView()
                                                       ->FirstFragment()
                                                       .ContentsProperties());
      GraphicsContext context(controller);
      context.SetPrinting(printing);
      PaintInfo info(context, CullRect::Infinite(), phase, false, flags);
      ImagePainter(layout).PaintReplaced(info, fragment.PaintOffset(), visit);
      const auto& items =
          controller.CommitNewDisplayItems().GetDisplayItemList();
      if (visits) {
        EXPECT_EQ(items.size(), 1u);
        if (items.size() != 1) {
          return -1;
        }
        auto copy = To<DrawingDisplayItem>(items[0]).GetPaintRecord();
        copy.SetIsReadBackDisallowed();
        EXPECT_TRUE(copy.has_read_back_disallowed_content());
        const auto* op = FirstDrawImageRectOp(copy);
        EXPECT_TRUE(op && op->image.is_read_back_disallowed() &&
                    !op->image.gallium_hint);
      }
    }
    return visits;
  };
  EXPECT_EQ(paint("direct"), 1);
  EXPECT_EQ(paint("selected"), 1);
  EXPECT_EQ(paint("scaled"), 1);
  for (const auto* id : {"alpha", "mask", "hidden", "filter", "transform",
                         "round", "animated", "outside"}) {
    EXPECT_EQ(paint(id), 0) << id;
  }
  EXPECT_EQ(paint("direct", PaintFlag::kPaintingSVGMask), 0);
  EXPECT_EQ(paint("direct", PaintFlag::kOmitCompositingInfo), 0);
  EXPECT_EQ(
      paint("direct", PaintFlag::kNoFlag, PaintPhase::kSelectionDragImage), 0);
  EXPECT_EQ(paint("direct", PaintFlag::kNoFlag, PaintPhase::kForeground, true),
            0);
  owner.setAttribute(html_names::kWidthAttr, AtomicString("40"));
  GetDocument().View()->UpdateAllLifecyclePhasesForTest();
  EXPECT_EQ(paint("direct"), 0);

  GetElementById("selected")
      ->setAttribute(html_names::kSrcsetAttr,
                     AtomicString("replacement.jpg 1x"));
  EXPECT_EQ(paint("selected"), 0);
  url_test_helpers::RegisterMockedURLUnregister(url);
  url_test_helpers::RegisterMockedURLUnregister(animation);
}

// The bitmap image codepath does not support subrect decoding and vetoes some
// optimizations if subrects are used to avoid bleeding (see:
// https://crbug.com/1404998#c12). We should prefer full draw image bounds for
// bitmap images until the bitmap src rect codepaths improve.
TEST_F(ImagePainterSimTest, ClippedBitmapSpriteSheetsUseFullBounds) {
  WebView().MainFrameViewWidget()->Resize(gfx::Size(800, 600));
  SimRequest main_resource("https://example.com/", "text/html");
  LoadURL("https://example.com/");
  main_resource.Complete(R"HTML(
    <!doctype html>
    <style>
      div {
        width: 1px;
        height: 1px;
        overflow: hidden;
        position: relative;
      }
      img {
        position: absolute;
        left: 0;
        top: -1px;
      }
    </style>
    <div>
      <!-- 2x3 image. -->
      <img src="data:image/gif;base64,R0lGODdhAgADAKEDAAAA//8AAAD/AP///ywAAAAAAgADAAACBEwkAAUAOw==">
    </div>
  )HTML");

  Compositor().BeginFrame();

  cc::PaintRecord record = GetDocument().View()->GetPaintRecord();
  const cc::DrawImageRectOp* draw_image_rect = FirstDrawImageRectOp(record);
  EXPECT_EQ(0, draw_image_rect->src.x());
  EXPECT_EQ(0, draw_image_rect->src.y());
  EXPECT_EQ(2, draw_image_rect->src.width());
  EXPECT_EQ(3, draw_image_rect->src.height());
}

}  // namespace blink
