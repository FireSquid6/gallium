// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "gallium/client/devtools.h"

#include "base/functional/bind.h"
#include "base/strings/string_number_conversions.h"
#include "base/strings/string_util.h"
#include "base/strings/utf_string_conversions.h"
#include "ui/color/color_id.h"
#include "ui/views/accessibility/view_accessibility.h"
#include "ui/views/background.h"
#include "ui/views/controls/button/md_text_button.h"
#include "ui/views/controls/label.h"
#include "ui/views/controls/scroll_view.h"
#include "ui/views/controls/textarea/textarea.h"
#include "ui/views/layout/box_layout.h"
#include "ui/views/widget/widget.h"

namespace gallium {

DevTools::DevTools(views::Widget& parent,
                   base::RepeatingClosure refresh,
                   base::OnceClosure close) {
  delegate_.SetCanResize(true);
  delegate_.SetTitle(u"Gallium DevTools — main document");
  delegate_.RegisterWindowClosingCallback(std::move(close));
  auto* panel = delegate_.SetContentsView(std::make_unique<views::View>());
  panel->SetBackground(
      views::CreateSolidBackground(ui::kColorWindowBackground));
  auto* layout = panel->SetLayoutManager(std::make_unique<views::BoxLayout>(
      views::BoxLayout::Orientation::kVertical, gfx::Insets(12), 6));
  panel->AddChildView(std::make_unique<views::MdTextButton>(
      std::move(refresh), u"Refresh DOM and console"));

  tree_ = panel->AddChildView(std::make_unique<views::ScrollView>());
  tree_->ClipHeightTo(0, 210);
  tree_->SetPreferredSize(gfx::Size(420, 210));
  layout->SetFlexForView(tree_, 3);
  selected_ =
      panel->AddChildView(std::make_unique<views::Label>(u"Reading DOM…"));

  filter_ = panel->AddChildView(std::make_unique<views::Textfield>());
  filter_->SetController(this);
  filter_->GetViewAccessibility().SetName(u"Filter console");
  filter_->SetPlaceholderText(u"Filter console by text or level");
  console_ = panel->AddChildView(std::make_unique<views::Textarea>());
  console_->SetReadOnly(true);
  console_->SetTextColorId(ui::kColorTextfieldForeground);
  console_->SetBackgroundColor(ui::kColorTextfieldBackground);
  console_->SetPreferredSize(gfx::Size(420, 140));
  console_->GetViewAccessibility().SetName(u"Console messages");
  layout->SetFlexForView(console_, 2);
  views::Widget::InitParams params(
      views::Widget::InitParams::CLIENT_OWNS_WIDGET);
  params.delegate = &delegate_;
  params.parent = parent.GetNativeView();
  auto bounds = parent.GetWindowBoundsInScreen();
  params.bounds = gfx::Rect(bounds.right() - 540, bounds.y() + 40, 520, 580);
  window_ = std::make_unique<views::Widget>();
  window_->Init(std::move(params));
  window_->Show();
}

DevTools::~DevTools() = default;

bool DevTools::open() const {
  return window_ && !window_->IsClosed();
}

void DevTools::Show(Inspection result) {
  snapshot_ = std::move(result);
  auto list = std::make_unique<views::View>();
  list->SetLayoutManager(std::make_unique<views::BoxLayout>(
      views::BoxLayout::Orientation::kVertical));
  for (size_t i = 0; i < snapshot_.dom.size(); ++i) {
    auto* row = list->AddChildView(std::make_unique<views::MdTextButton>(
        base::BindRepeating(&DevTools::Select, base::Unretained(this), i),
        base::UTF8ToUTF16(snapshot_.dom[i])));
    row->SetHorizontalAlignment(gfx::ALIGN_LEFT);
  }
  list->SizeToPreferredSize();
  tree_->SetContents(std::move(list));
  selected_->SetText(u"DOM snapshot — select an element");
  Filter();
}

void DevTools::Select(size_t index) {
  selected_->SetText(u"Element " + base::NumberToString16(index + 1) + u": " +
                     base::UTF8ToUTF16(snapshot_.dom[index]));
}

void DevTools::ContentsChanged(views::Textfield*, const std::u16string&) {
  Filter();
}

void DevTools::Filter() {
  auto query = base::ToLowerASCII(base::UTF16ToUTF8(filter_->GetText()));
  std::string text;
  for (const auto& line : snapshot_.console) {
    if (base::ToLowerASCII(line).contains(query)) {
      text += line + "\n";
    }
  }
  console_->SetText(base::UTF8ToUTF16(text));
}

}  // namespace gallium
