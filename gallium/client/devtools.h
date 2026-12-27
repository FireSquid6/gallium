// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef GALLIUM_CLIENT_DEVTOOLS_H_
#define GALLIUM_CLIENT_DEVTOOLS_H_

#include "base/memory/raw_ptr.h"
#include "gallium/client/browser.h"
#include "ui/views/controls/textfield/textfield_controller.h"
#include "ui/views/widget/widget_delegate.h"

namespace views {
class Label;
class ScrollView;
class Textarea;
}  // namespace views

namespace gallium {

class DevTools final : public views::TextfieldController {
 public:
  DevTools(views::Widget& parent,
           base::RepeatingClosure refresh,
           base::OnceClosure close);
  ~DevTools() override;
  void Show(Inspection result);
  bool open() const;

 private:
  void Select(size_t index);
  void ContentsChanged(views::Textfield*, const std::u16string&) override;
  void Filter();
  views::WidgetDelegate delegate_;
  std::unique_ptr<views::Widget> window_;
  Inspection snapshot_{};
  raw_ptr<views::ScrollView> tree_;
  raw_ptr<views::Label> selected_;
  raw_ptr<views::Textfield> filter_;
  raw_ptr<views::Textarea> console_;
};

}  // namespace gallium
#endif  // GALLIUM_CLIENT_DEVTOOLS_H_
