// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "gallium/client/picker.h"

#include <algorithm>
#include <atomic>
#include <cstdio>
#include <deque>
#include <limits>
#include <memory>
#include <optional>
#include <string>
#include <utility>
#include <vector>

#include "base/functional/bind.h"
#include "base/memory/raw_ptr.h"
#include "base/memory/ref_counted_delete_on_sequence.h"
#include "base/memory/weak_ptr.h"
#include "base/notreached.h"
#include "base/strings/utf_string_conversions.h"
#include "base/task/single_thread_task_runner.h"
#include "base/task/thread_pool.h"
#include "gallium/client/audio.h"
#include "gallium/client/browser.h"
#include "gallium/client/devtools.h"
#include "gallium/client/input.h"
#include "gallium/client/local_file.h"
#include "gallium/client/preview.h"
#include "gallium/client/snapshot.h"
#include "gallium/client/ssh_stream.h"
#include "gallium/protocol/session.h"
#include "ui/base/accelerators/accelerator.h"
#include "ui/base/clipboard/clipboard.h"
#include "ui/base/clipboard/scoped_clipboard_writer.h"
#include "ui/base/metadata/metadata_header_macros.h"
#include "ui/base/metadata/metadata_impl_macros.h"
#include "ui/base/models/image_model.h"
#include "ui/base/models/simple_combobox_model.h"
#include "ui/color/color_id.h"
#include "ui/events/keycodes/keyboard_codes.h"
#include "ui/gfx/image/image_skia.h"
#include "ui/shell_dialogs/select_file_dialog.h"
#include "ui/shell_dialogs/select_file_policy.h"
#include "ui/shell_dialogs/selected_file_info.h"
#include "ui/views/accessibility/view_accessibility.h"
#include "ui/views/background.h"
#include "ui/views/controls/button/md_text_button.h"
#include "ui/views/controls/combobox/combobox.h"
#include "ui/views/controls/image_view.h"
#include "ui/views/controls/label.h"
#include "ui/views/controls/tabbed_pane/tabbed_pane.h"
#include "ui/views/controls/tabbed_pane/tabbed_pane_listener.h"
#include "ui/views/controls/textfield/textfield.h"
#include "ui/views/controls/textfield/textfield_controller.h"
#include "ui/views/layout/box_layout.h"
#include "ui/views/view.h"
#include "ui/views/widget/widget.h"
#include "ui/views/widget/widget_delegate.h"
#include "url/origin.h"

namespace gallium {
namespace {

enum class Action { kConnect, kRefresh, kCreate, kSelect };

struct Reply {
  std::u16string message;
  bool connected = true;
  std::optional<SessionNames> names = std::nullopt;
  std::u16string created = {};
  std::string reconnect_id = {};
  bool retry = false;
};

class Connection : public base::RefCountedDeleteOnSequence<Connection> {
 public:
  explicit Connection(scoped_refptr<base::SequencedTaskRunner> reader);
  Reply Run(Action action, std::string value);
  Reply Resume(std::string destination, std::string id);
  Update NextPage();
  SessionStatus Send(Command command) {
    return browser_.Write(client_, command);
  }
  bool ResetPending(int view) const { return view && reset_ == view; }
  void ResetView(int view) { reset_ = view; }
  void Shutdown() { stream_.Shutdown(); }

 private:
  friend class base::RefCountedDeleteOnSequence<Connection>;
  friend class base::DeleteHelper<Connection>;
  ~Connection();
  Reply Connect(std::string_view destination);
  Reply Error(SessionStatus status);

  std::atomic<int> reset_ = 0;
  BrowserStream browser_;
  SshStream stream_;
  SessionClient client_{stream_, SessionBuildId()};
};

Connection::Connection(scoped_refptr<base::SequencedTaskRunner> reader)
    : RefCountedDeleteOnSequence(std::move(reader)) {}
Connection::~Connection() = default;

Reply Connection::Connect(std::string_view destination) {
  auto error = stream_.Start(destination);
  if (!error.empty()) {
    return {std::u16string(error), false};
  }
  auto status = client_.Handshake();
  return status == SessionStatus::kOk ? Reply{} : Error(status);
}

Reply Connection::Resume(std::string destination, std::string id) {
  auto reply = Connect(destination);
  if (!reply.connected) {
    return reply;
  }
  auto status = client_.Resume(id);
  if (status == SessionStatus::kNotFound) {
    return {u"Session gone, server restarted or reconnect ID expired.", false};
  }
  if (status != SessionStatus::kOk) {
    return Error(status);
  }
  return {.message = u"Waiting for session…",
          .reconnect_id = client_.reconnect_id()};
}

Reply Connection::Run(Action action, std::string value) {
  SessionStatus status = SessionStatus::kOk;
  switch (action) {
    case Action::kConnect: {
      auto reply = Connect(value);
      if (!reply.connected) {
        return reply;
      }
      break;
    }
    case Action::kRefresh:
      break;
    case Action::kCreate:
      status = client_.Create(value);
      break;
    case Action::kSelect:
      status = client_.Select(value);
      if (status == SessionStatus::kOk) {
        return {.message = u"Selected: " + base::UTF8ToUTF16(value),
                .reconnect_id = client_.reconnect_id()};
      }
      break;
  }
  if (status != SessionStatus::kOk) {
    return Error(status);
  }
  auto names = client_.List();
  if (!names.has_value()) {
    return Error(names.error());
  }
  Reply reply{names->empty() ? u"Connected. Create your first session."
                             : u"Connected. Choose a session."};
  reply.names = std::move(*names);
  if (action == Action::kCreate) {
    reply.created = base::UTF8ToUTF16(value);
    reply.message = u"Created: " + reply.created;
  }
  return reply;
}

Update Connection::NextPage() {
  if (!stream_.WaitForSnapshot()) {
    return base::unexpected(PageError::kOffline);
  }
  return browser_.Read(client_, reset_.exchange(0));
}

Reply Connection::Error(SessionStatus status) {
  switch (status) {
    case SessionStatus::kDisconnected: {
      const auto failure = stream_.Disconnected();
      return {.message = std::u16string(failure.message),
              .connected = false,
              .retry = failure.retry};
    }
    case SessionStatus::kIncompatible:
      return {
          u"Incompatible Gallium builds. Install matching client and server "
          u"versions.",
          false};
    case SessionStatus::kProtocolError:
      return {u"Invalid response from the Gallium bridge.", false};
    case SessionStatus::kInvalidName:
      return {u"Use 1–128 UTF-8 bytes without controls or surrounding spaces."};
    case SessionStatus::kAlreadyExists:
      return {u"A session with that name already exists."};
    case SessionStatus::kFull:
      return {u"The server has reached its session limit."};
    case SessionStatus::kNotFound:
      return {u"Session no longer available. Refresh the list."};
    case SessionStatus::kOk:
      NOTREACHED();
  }
}

class PageView final : public views::ImageView {
  METADATA_HEADER(PageView, views::ImageView)

 public:
  using Send = base::RepeatingCallback<void(std::string_view, base::DictValue)>;
  explicit PageView(Send send);
  ~PageView() override;

  gfx::Size GetMinimumSize() const override { return {}; }

  void OnBoundsChanged(const gfx::Rect& previous) override {
    if (previous.size() != size()) {
      StopPreview();
    }
    UpdateScale();
    ImageView::OnBoundsChanged(previous);
    ResizeIfNeeded();
  }

  void SetControl(int view) {
    CancelClipboard();
    display_.CancelInput();
    controlled_ = view;
    display_.RequestViewport({});
    ResizeIfNeeded();
  }

  void OnDeviceScaleFactorChanged(float old_scale, float new_scale) override {
    StopPreview();
    ImageView::OnDeviceScaleFactorChanged(old_scale, new_scale);
  }

  bool ShowPage(const BrowserState& state, const Page& page) {
    if (!display_.Show(state, page)) {
      return false;
    }
    viewport_ = gfx::Size(page.bitmap.width(), page.bitmap.height());
    UpdateScale();
    Display();
    return true;
  }

  void CancelInput() {
    display_.CancelInput();
    StopPreview(/*invalidate=*/true);
  }

  void StopPreview(bool invalidate = false) {
    CancelClipboard();
    const bool restore = display_.preview().has_value();
    if (invalidate) {
      display_.InvalidateLease();
    } else {
      display_.StopPreview();
    }
    if (restore) {
      Display();
    }
  }

  void Wheel(const BrowserState& state,
             base::DictValue fields,
             base::FunctionRef<bool(Command)> enqueue) {
    CancelClipboard();
    const auto before = display_.revision();
    const bool idle = HasFocus() && GetWidget()->IsActive() &&
                      !GetWidget()->HasCapture() &&
                      viewport_ == GetImageBounds().size();
    if (display_.Wheel(state, std::move(fields), idle, enqueue) &&
        display_.revision() != before) {
      Display();
    }
  }

  int presented() const { return display_.presented(); }

  void ClearPage() {
    display_.Clear();
    viewport_ = {};
    CancelClipboard();
    SetImage(ui::ImageModel());
  }

  void OnPaint(gfx::Canvas* canvas) override {
    const auto revision = display_.revision();
    ImageView::OnPaint(canvas);
    if (GetImageBounds().IsEmpty() || revision != display_.revision()) {
      return;
    }
    if (display_.Painted(revision)) {
      fprintf(stderr, "gallium present commit=%d\n", presented());
    } else if (auto y = display_.preview()) {
      fprintf(stderr, "gallium preview presented=%d y=%d\n", presented(), *y);
    }
  }

  void ClipboardReply(const ClipboardText& reply) {
    if (reply.view != controlled_ || reply.intent != copy_intent_ ||
        !CanUseClipboard()) {
      return;
    }
    CancelClipboard();
    ui::ScopedClipboardWriter writer(ui::ClipboardBuffer::kCopyPaste);
    writer.WriteText(base::UTF8ToUTF16(reply.text));
  }

 private:
  void Display() {
    SetImage(ui::ImageModel::FromImageSkia(
        gfx::ImageSkia::CreateFrom1xBitmap(display_.bitmap())));
  }

  void UpdateScale() {
    auto size = FitPage(viewport_, GetContentsBounds().size());
    if (size != GetImageBounds().size()) {
      SetImageSize(size);
    }
  }

  void ResizeIfNeeded() {
    auto size = GetContentsBounds().size();
    if (!controlled_ || size.IsEmpty()) {
      return;
    }
    size.SetToMin(gfx::Size(kMaxViewportDimension, kMaxViewportDimension));
    if (display_.RequestViewport(size)) {
      send_.Run("resize", base::DictValue()
                              .Set("width", size.width())
                              .Set("height", size.height()));
    }
  }

  bool Mouse(const ui::MouseEvent& event, bool captured) {
    auto point =
        ViewportPoint(viewport_, GetImageBounds(), event.location(), captured);
    if (!point || !controlled_ ||
        (event.flags() &
         (ui::EF_BACK_MOUSE_BUTTON | ui::EF_FORWARD_MOUSE_BUTTON))) {
      return false;
    }
    auto fields = MouseFields(event, *point);
    if (!display_.Allows("mouse", fields)) {
      return false;
    }
    send_.Run("mouse", std::move(fields));
    return true;
  }

  bool CancelDrag() {
    return display_.CancelDrag([this] {
      // Never synthesize an activating mouseup to clean up lost capture.
      ClearPage();
      send_.Run("reset", {});
    });
  }

  bool OnMousePressed(const ui::MouseEvent& event) override {
    // RootView gives a chord only one release callback.
    if (CancelDrag()) {
      return true;
    }
    if (!Mouse(event, false)) {
      return false;
    }
    RequestFocus();
    display_.Press();
    return true;
  }
  void OnMouseMoved(const ui::MouseEvent& event) override {
    Mouse(event, false);
  }
  bool OnMouseDragged(const ui::MouseEvent& event) override {
    return display_.dragging() && Mouse(event, true);
  }
  void OnMouseReleased(const ui::MouseEvent& event) override {
    if (display_.EndDrag()) {
      Mouse(event, true);
    }
  }
  void OnMouseCaptureLost() override { CancelDrag(); }
  bool OnMouseWheel(const ui::MouseWheelEvent& event) override {
    // RootView dispatches the original wheel event in root coordinates.
    auto location = ConvertPointToTarget(GetWidget()->GetRootView(), this,
                                         event.location());
    auto point = ViewportPoint(viewport_, GetImageBounds(), location, false);
    if (!point || !controlled_ || !presented()) {
      return false;
    }
    if (event.IsAnyButton() || (event.flags() & ui::EF_SCROLL_BY_PAGE)) {
      StopPreview();
    }
    send_.Run("wheel", WheelFields(event, *point));
    return true;
  }

  bool CanUseClipboard() const {
    return controlled_ && display_.Allows("paste", {}) && HasFocus() &&
           GetWidget()->IsActive();
  }
  void CancelClipboard() {
    copy_intent_ = 0;
    weak_.InvalidateWeakPtrs();
  }
  void OnBlur() override {
    display_.Blur([this](base::DictValue fields) {
      send_.Run("key", std::move(fields));
    });
    StopPreview();
    ImageView::OnBlur();
  }
  void Paste(std::u16string text) {
    if (CanUseClipboard() && !text.empty() && text.size() <= kClipboardLimit) {
      send_.Run("paste",
                base::DictValue().Set("text", base::UTF16ToUTF8(text)));
    }
  }
  bool SkipDefaultKeyEventProcessing(const ui::KeyEvent& event) override {
    return event.key_code() == ui::VKEY_TAB && !event.IsControlDown();
  }
  bool OnKeyPressed(const ui::KeyEvent& event) override { return Key(event); }
  bool OnKeyReleased(const ui::KeyEvent& event) override { return Key(event); }
  bool Key(const ui::KeyEvent& event) {
    if (!controlled_ || viewport_.IsEmpty() || !HasFocus()) {
      return false;
    }
    auto code = event.key_code();
    if (event.type() == ui::EventType::kKeyReleased || !event.IsControlDown() ||
        event.IsAltDown() || event.IsShiftDown() ||
        (code != ui::VKEY_C && code != ui::VKEY_X && code != ui::VKEY_V)) {
      auto fields = KeyFields(event);
      if (display_.Key(fields, event.is_repeat())) {
        send_.Run("key", std::move(fields));
      }
      return true;
    }
    if (event.is_repeat() || !CanUseClipboard()) {
      return true;
    }
    CancelClipboard();
    if (code == ui::VKEY_V) {
      ui::Clipboard::GetForCurrentThread()->ReadText(
          ui::ClipboardBuffer::kCopyPaste, std::nullopt,
          base::BindOnce(&PageView::Paste, weak_.GetWeakPtr()));
    } else if (next_intent_ < std::numeric_limits<int>::max()) {
      copy_intent_ = ++next_intent_;
      send_.Run(code == ui::VKEY_C ? "copy" : "cut",
                base::DictValue().Set("intent", copy_intent_));
    }
    return true;
  }

  Send send_;
  int controlled_ = 0;
  int next_intent_ = 0;
  int copy_intent_ = 0;
  gfx::Size viewport_;
  Presentation display_;
  base::WeakPtrFactory<PageView> weak_{this};
};

PageView::PageView(Send send) : send_(std::move(send)) {
  SetFocusBehavior(FocusBehavior::ALWAYS);
  GetViewAccessibility().SetName(u"Remote page");
  SetImageSize({});
}
PageView::~PageView() = default;

BEGIN_METADATA(PageView)
END_METADATA

class Picker final : public views::View,
                     public ui::SelectFileDialog::Listener,
                     public views::TabbedPaneListener,
                     public views::TextfieldController {
  METADATA_HEADER(Picker, views::View)

 public:
  explicit Picker(views::WidgetDelegate& window);
  ~Picker() override;

  // The current page bitmap must not become the window's minimum size.
  gfx::Size GetMinimumSize() const override { return {}; }

 private:
  void Run(Action action);
  void Finish(Reply reply);
  void OpenPage(const std::u16string& selected);
  void BuildWorkView();
  void ConfirmDestroy(bool show);
  void ReturnToPicker(std::u16string_view message);
  void Retry();
  void Resume();
  void Resumed(Reply reply);
  void ClearWork();
  bool AcceleratorPressed(const ui::Accelerator& accelerator) override;
  void ReadPage();
  void Present(Update update);
  void SendFlow(std::optional<std::string> json, bool demand = false);
  void RequestImages();
  void ShowState(BrowserState state);
  void Send(std::string_view op, base::DictValue fields = {});
  bool Queue(Command command, bool move);
  void WriteNext();
  void Sent(SessionStatus status);
  void Navigate(std::string_view op);
  bool HandleKeyEvent(views::Textfield* sender,
                      const ui::KeyEvent& event) override;
  void TabSelectedAt(int index) override;
  void Close(std::u16string_view message);

  void Inspect(std::string_view action);
  std::unique_ptr<DevTools> tools_;
  int retired_ticket_ = 0;
  raw_ptr<views::MdTextButton> inspect_ = nullptr;
  void DecidePermission(std::string_view action);
  void FileEvent(FileMessage message);
  void FileSelected(const ui::SelectedFileInfo& file, int index) override;
  void FileSelectionCanceled() override;
  void ClearFile();
  void Uploaded(int id, std::optional<base::DictValue> fields);
  void Saved(bool ok);
  scoped_refptr<ui::SelectFileDialog> dialog_;
  base::TimeTicks gesture_;
  int file_id_ = 0;
  int file_size_ = 0;
  base::FilePath save_path_;
  BrowserState state_;
  AudioPlayback audio_;
  int video_layer_ = 0;
  int audio_player_ = -1;
  raw_ptr<views::View> work_ = nullptr;
  raw_ptr<views::View> toolbar_ = nullptr;
  raw_ptr<views::View> confirmation_ = nullptr;
  raw_ptr<views::View> permission_ = nullptr;
  raw_ptr<views::Label> permission_label_ = nullptr;
  raw_ptr<views::MdTextButton> new_tab_ = nullptr;
  raw_ptr<views::MdTextButton> close_tab_ = nullptr;
  raw_ptr<views::MdTextButton> takeover_ = nullptr;
  raw_ptr<views::MdTextButton> destroy_ = nullptr;
  raw_ptr<views::TabbedPaneTabStrip> tabs_ = nullptr;
  raw_ptr<views::MdTextButton> back_ = nullptr;
  raw_ptr<views::MdTextButton> forward_ = nullptr;
  raw_ptr<views::MdTextButton> reload_ = nullptr;
  raw_ptr<views::Textfield> address_ = nullptr;
  raw_ptr<PageView> page_ = nullptr;
  std::u16string render_status_;
  std::u16string selected_;
  std::string reconnect_id_;
  ReconnectTimer retry_;
  raw_ptr<views::MdTextButton> return_ = nullptr;

  raw_ptr<views::Textfield> destination_;
  raw_ptr<views::MdTextButton> connect_;
  raw_ptr<views::Combobox> sessions_;
  raw_ptr<views::MdTextButton> select_;
  raw_ptr<views::MdTextButton> refresh_;
  raw_ptr<views::Textfield> name_;
  raw_ptr<views::MdTextButton> create_;
  raw_ptr<views::Label> status_;
  scoped_refptr<base::SingleThreadTaskRunner> reader_;
  scoped_refptr<base::SequencedTaskRunner> writer_;
  scoped_refptr<Connection> connection_;
  ImageMisses misses_;
  bool requesting_ = false;
  std::deque<Command> pending_;
  bool writing_ = false;
  bool last_move_ = false;
  base::WeakPtrFactory<Picker> weak_{this};
};

Picker::Picker(views::WidgetDelegate& window) {
  SetBackground(views::CreateSolidBackground(ui::kColorWindowBackground));
  SetLayoutManager(std::make_unique<views::BoxLayout>(
      views::BoxLayout::Orientation::kVertical, gfx::Insets(24), 10));
  auto add_button = [this](Action action, std::u16string_view title) {
    return AddChildView(std::make_unique<views::MdTextButton>(
        base::BindRepeating(&Picker::Run, base::Unretained(this), action),
        title));
  };
  auto add_label = [this](std::u16string_view title) {
    auto* label = AddChildView(std::make_unique<views::Label>(title));
    label->SetHorizontalAlignment(gfx::ALIGN_LEFT);
    return label;
  };

  auto* destination_label = add_label(u"SSH destination");
  destination_ = AddChildView(std::make_unique<views::Textfield>());
  destination_->GetViewAccessibility().SetName(*destination_label);
  destination_->SetPlaceholderText(u"SSH alias or user@host");
  window.SetInitiallyFocusedView(destination_);
  connect_ = add_button(Action::kConnect, u"Connect");

  auto* sessions_label = add_label(u"Remote sessions");
  sessions_ = AddChildView(std::make_unique<views::Combobox>());
  sessions_->GetViewAccessibility().SetName(*sessions_label);
  select_ = add_button(Action::kSelect, u"Select session");
  refresh_ = add_button(Action::kRefresh, u"Refresh list");

  auto* name_label = add_label(u"New session name");
  name_ = AddChildView(std::make_unique<views::Textfield>());
  name_->GetViewAccessibility().SetName(*name_label);
  create_ = add_button(Action::kCreate, u"Create session");
  status_ = add_label(u"");
  status_->SetMultiLine(true);
  status_->SetAllowCharacterBreak(true);
  Finish({u"Enter a destination to connect.", false});
}

Picker::~Picker() {
  ClearFile();
  if (connection_) {
    connection_->Shutdown();
  }
  if (tabs_) {
    tabs_->set_listener(nullptr);
    address_->SetController(nullptr);
  }
}

void Picker::Run(Action action) {
  std::string value;
  if (action == Action::kConnect) {
    if (connection_) {
      Finish({u"Disconnected.", false});
      return;
    }
    value = base::UTF16ToUTF8(destination_->GetText());
    // Linux ties the SSH parent-death signal to its launching thread.
    reader_ = base::ThreadPool::CreateSingleThreadTaskRunner(
        {base::MayBlock(), base::WithBaseSyncPrimitives(),
         base::TaskShutdownBehavior::CONTINUE_ON_SHUTDOWN},
        base::SingleThreadTaskRunnerThreadMode::DEDICATED);
    connection_ = base::MakeRefCounted<Connection>(reader_);
  } else if (action == Action::kCreate) {
    value = base::UTF16ToUTF8(name_->GetText());
  } else if (action == Action::kSelect) {
    value = base::UTF16ToUTF8(
        sessions_->GetModel()->GetItemAt(*sessions_->GetSelectedIndex()));
  }
  SetEnabled(false);
  status_->SetText(action == Action::kConnect ? u"Connecting over SSH…"
                                              : u"Waiting for server…");
  reader_->PostTaskAndReplyWithResult(
      FROM_HERE,
      base::BindOnce(&Connection::Run, connection_, action, std::move(value)),
      base::BindOnce(&Picker::Finish, weak_.GetWeakPtr()));
}

void Picker::Finish(Reply reply) {
  if (!reply.reconnect_id.empty()) {
    reconnect_id_ = std::move(reply.reconnect_id);
    OpenPage(reply.message);
    return;
  }
  if (!reply.connected) {
    connection_.reset();
    reply.names.emplace();
    name_->SetText(u"");
  }
  if (reply.names) {
    std::vector<ui::SimpleComboboxModel::Item> items;
    for (const auto& name : *reply.names) {
      items.emplace_back(base::UTF8ToUTF16(name));
    }
    sessions_->SetOwnedModel(
        std::make_unique<ui::SimpleComboboxModel>(std::move(items)));
  }
  if (!reply.created.empty()) {
    sessions_->SelectValue(reply.created);
    name_->SetText(u"");
  }
  destination_->SetReadOnly(reply.connected);
  connect_->SetText(reply.connected ? u"Disconnect" : u"Connect");
  refresh_->SetEnabled(reply.connected);
  sessions_->SetEnabled(sessions_->GetSelectedIndex().has_value());
  select_->SetEnabled(sessions_->GetSelectedIndex().has_value());
  name_->SetEnabled(reply.connected);
  create_->SetEnabled(reply.connected);
  status_->SetText(reply.message);
  SetEnabled(true);
}

void Picker::OpenPage(const std::u16string& selected) {
  for (views::View* child : children()) {
    child->SetVisible(child == status_ || child == work_);
  }
  SetEnabled(true);
  auto* layout = SetLayoutManager(std::make_unique<views::BoxLayout>(
      views::BoxLayout::Orientation::kVertical, gfx::Insets(8), 4));
  if (!work_) {
    BuildWorkView();
  }
  layout->SetFlexForView(work_, 1);
  writer_ = base::ThreadPool::CreateSequencedTaskRunner({base::MayBlock()});
  selected_ = selected;
  status_->SetMultiLine(false);
  status_->SetText(selected + u" — Waiting for page…");
  GetWidget()->widget_delegate()->SetTitle(u"Gallium — " + selected);
  GetWidget()->CenterWindow(gfx::Size(1000, 706));
  ReadPage();
}

void Picker::BuildWorkView() {
  work_ = AddChildView(std::make_unique<views::View>());
  return_ = work_->AddChildView(std::make_unique<views::MdTextButton>(
      base::BindRepeating(&Picker::ReturnToPicker, base::Unretained(this),
                          u"Disconnected. Connect to choose a session."),
      u"Return to sessions"));
  return_->SetVisible(false);
  auto* layout = work_->SetLayoutManager(std::make_unique<views::BoxLayout>(
      views::BoxLayout::Orientation::kVertical, gfx::Insets(), 4));
  tabs_ = work_->AddChildView(std::make_unique<views::TabbedPaneTabStrip>(
      views::TabbedPane::Orientation::kHorizontal,
      views::TabbedPane::TabStripStyle::kBorder, nullptr));
  // The strip's border painter requires at least one tab.
  tabs_->SetVisible(false);
  permission_ = work_->AddChildView(std::make_unique<views::View>());
  permission_->SetLayoutManager(std::make_unique<views::BoxLayout>(
      views::BoxLayout::Orientation::kHorizontal, gfx::Insets(), 8));
  permission_label_ =
      permission_->AddChildView(std::make_unique<views::Label>());
  auto decision = [this](const char* action, std::u16string_view text) {
    return permission_->AddChildView(std::make_unique<views::MdTextButton>(
        base::BindRepeating(&Picker::DecidePermission, base::Unretained(this),
                            action),
        text));
  };
  decision("dismiss", u"Dismiss");
  decision("deny", u"Deny");
  decision("allow", u"Allow");
  permission_->SetVisible(false);
  toolbar_ = work_->AddChildView(std::make_unique<views::View>());
  auto* row = toolbar_->SetLayoutManager(std::make_unique<views::BoxLayout>(
      views::BoxLayout::Orientation::kHorizontal, gfx::Insets(), 5));
  auto button = [this](const char* op, std::u16string_view title) {
    auto* view = toolbar_->AddChildView(std::make_unique<views::MdTextButton>(
        base::BindRepeating(&Picker::Navigate, base::Unretained(this), op),
        title));
    view->SetEnabled(false);
    return view;
  };
  back_ = button("back", u"Back");
  forward_ = button("forward", u"Forward");
  reload_ = button("reload", u"Reload");
  address_ = toolbar_->AddChildView(std::make_unique<views::Textfield>());
  address_->GetViewAccessibility().SetName(u"Address");
  address_->SetController(this);
  address_->SetReadOnly(true);
  row->SetFlexForView(address_, 1);
  inspect_ = button("inspect", u"DevTools");
  new_tab_ = button("newTab", u"New tab");
  close_tab_ = button("closeTab", u"Close tab");
  takeover_ = button("takeover", u"Take control");
  takeover_->SetVisible(false);
  destroy_ = toolbar_->AddChildView(std::make_unique<views::MdTextButton>(
      base::BindRepeating(&Picker::ConfirmDestroy, base::Unretained(this),
                          true),
      u"Destroy session…"));
  destroy_->SetEnabled(false);

  confirmation_ = work_->AddChildView(std::make_unique<views::View>());
  confirmation_->SetLayoutManager(std::make_unique<views::BoxLayout>(
      views::BoxLayout::Orientation::kHorizontal, gfx::Insets(), 8));
  confirmation_->AddChildView(std::make_unique<views::MdTextButton>(
      base::BindRepeating(&Picker::ConfirmDestroy, base::Unretained(this),
                          false),
      u"Cancel"));
  confirmation_->AddChildView(std::make_unique<views::MdTextButton>(
      base::BindRepeating(&Picker::Navigate, base::Unretained(this),
                          "destroySession"),
      u"Destroy for everyone"));
  confirmation_->AddChildView(std::make_unique<views::Label>(
      u"Destroy this session and close all its tabs? This cannot be undone."));
  confirmation_->SetVisible(false);
  page_ = work_->AddChildView(std::make_unique<PageView>(
      base::BindRepeating(&Picker::Send, base::Unretained(this))));
  layout->SetFlexForView(page_, 1);
  AddAccelerator(ui::Accelerator(ui::VKEY_F12, ui::EF_NONE));
  AddAccelerator(ui::Accelerator(ui::VKEY_L, ui::EF_CONTROL_DOWN));
  AddAccelerator(ui::Accelerator(ui::VKEY_R, ui::EF_CONTROL_DOWN));
  AddAccelerator(
      ui::Accelerator(ui::VKEY_R, ui::EF_CONTROL_DOWN | ui::EF_SHIFT_DOWN));
}

void Picker::ConfirmDestroy(bool show) {
  toolbar_->SetVisible(!show);
  confirmation_->SetVisible(show);
}

void Picker::ReturnToPicker(std::u16string_view message) {
  Close(message);
  retry_.Reset();
  reconnect_id_.clear();
  return_->SetVisible(false);
  for (views::View* child : children()) {
    child->SetVisible(child != work_);
  }
  SetLayoutManager(std::make_unique<views::BoxLayout>(
      views::BoxLayout::Orientation::kVertical, gfx::Insets(24), 10));
  status_->SetMultiLine(true);
  Finish({std::u16string(message), false});
  GetWidget()->widget_delegate()->SetTitle(u"Gallium — Sessions");
  GetWidget()->CenterWindow(gfx::Size(520, 560));
  destination_->RequestFocus();
}

bool Picker::AcceleratorPressed(const ui::Accelerator& accelerator) {
  if (!connection_ || !state_.view) {
    return true;
  }
  if (accelerator.key_code() == ui::VKEY_F12) {
    Navigate("inspect");
  } else if (accelerator.key_code() == ui::VKEY_L) {
    address_->RequestFocus();
    address_->SelectAll(false);
  } else if (accelerator.IsShiftDown()) {
    page_->ClearPage();
    status_->SetText(u"Waiting for fresh page…");
    Send("reset");
  } else {
    Navigate("reload");
  }
  return true;
}

void Picker::Inspect(std::string_view action) {
  if (!tools_ || !state_.ticket) {
    return;
  }
  Send("inspect",
       base::DictValue().Set("action", action).Set("ticket", state_.ticket));
  if (action == "close") {
    retired_ticket_ = state_.ticket;
    state_.ticket = 0;
    inspect_->SetEnabled(false);
  }
}

void Picker::Navigate(std::string_view op) {
  if (op == "inspect") {
    if (!state_.ticket || !GetWidget()->IsActive()) {
      return;
    }
    if (tools_ && tools_->open()) {
      Inspect("refresh");
      return;
    }
    tools_ = std::make_unique<DevTools>(
        *GetWidget(),
        base::BindRepeating(&Picker::Inspect, weak_.GetWeakPtr(), "refresh"),
        base::BindOnce(&Picker::Inspect, weak_.GetWeakPtr(), "close"));
    Inspect("open");
    return;
  }
  if (op == "destroySession") {
    ConfirmDestroy(false);
  }
  page_->RequestFocus();
  Send(op);
}

bool Picker::HandleKeyEvent(views::Textfield* sender,
                            const ui::KeyEvent& event) {
  if (event.type() != ui::EventType::kKeyPressed ||
      event.key_code() != ui::VKEY_RETURN) {
    return false;
  }
  auto url = base::UTF16ToUTF8(sender->GetText());
  if (!url.empty() && state_.claim) {
    page_->RequestFocus();
    Send("navigate", base::DictValue().Set("url", std::move(url)));
  }
  return true;
}

void Picker::TabSelectedAt(int index) {
  int target = state_.tabs.at(index).view;
  if (target != state_.view) {
    Send("selectTab", base::DictValue().Set("target", target));
  }
}

void Picker::SendFlow(std::optional<std::string> json, bool demand) {
  auto done = base::BindOnce(
      [](base::WeakPtr<Picker> picker, bool demand, SessionStatus status) {
        if (!picker) {
          return;
        }
        if (status != SessionStatus::kOk) {
          picker->Retry();
        } else if (demand) {
          picker->requesting_ = false;
          picker->RequestImages();
        }
      },
      weak_.GetWeakPtr(), demand);
  if (!PostFlow(*writer_, std::move(json),
                base::BindOnce(&Connection::Send, connection_),
                std::move(done))) {
    Retry();
  }
}

void Picker::RequestImages() {
  if (requesting_ || !writer_ || connection_->ResetPending(state_.view)) {
    return;
  }
  auto need = misses_.Take(state_.view);
  if (!need) {
    return;
  }
  // Keep at most one batch posted so input and credits get a writer turn.
  requesting_ = true;
  SendFlow(need->Encode(), /*demand=*/true);
}

void Picker::Send(std::string_view op, base::DictValue fields) {
  if (!connection_ || !writer_) {
    return;
  }
  if (op == "wheel") {
    page_->Wheel(state_, std::move(fields), [this](Command command) {
      return Queue(std::move(command), false);
    });
    return;
  }
  if (op == "mouse" || op == "key" || op == "copy" || op == "cut" ||
      op == "paste") {
    fields.Set("presented", page_->presented());
  }
  auto* type = fields.FindString("type");
  if ((op == "mouse" || op == "key") && type && *type == "down") {
    gesture_ = base::TimeTicks::Now();
  }
  bool move = op == "mouse" && *fields.FindString("type") == "move";
  auto json = EncodeCommand(state_, op, std::move(fields));
  if (!json) {
    status_->SetText(u"Command unavailable or text too large.");
    return;
  }
  if (op == "reset" || op == "selectTab" || op == "navigate" ||
      op == "closeTab" || op == "newTab" || op == "destroySession" ||
      op == "reload" || op == "back" || op == "forward") {
    if (tools_) {
      Inspect("close");
      tools_.reset();
      if (!writer_) {
        // Enqueuing close can itself hit backpressure and start a reconnect.
        return;
      }
    }
    if (op == "selectTab" || op == "newTab") {
      page_->StopPreview();
    } else {
      page_->CancelInput();
    }
    if (op != "reset") {
      ClearFile();
    }
    video_layer_ = 0;
    audio_player_ = -1;
    audio_.Stop();
  }
  if (op == "reset") {
    misses_ = {};
    connection_->ResetView(state_.view);
    fprintf(stderr, "gallium request snapshot\n");
  }
  if (op == "resize" || op == "takeover") {
    page_->CancelInput();
  }
  Queue({std::move(*json), {}, op == "reset" ? state_.view : 0}, move);
}

bool Picker::Queue(Command command, bool move) {
  // Collapse only adjacent moves. Never drop a release or replay queued input.
  if (move && last_move_ && !pending_.empty()) {
    pending_.back() = std::move(command);
    return true;
  }
  if (pending_.size() >= 128) {
    Retry();
    return false;
  }
  pending_.push_back(std::move(command));
  last_move_ = move;
  WriteNext();
  return writing_;
}

void Picker::WriteNext() {
  if (writing_ || pending_.empty()) {
    return;
  }
  writing_ = writer_->PostTaskAndReplyWithResult(
      FROM_HERE,
      base::BindOnce(&Connection::Send, connection_,
                     std::move(pending_.front())),
      base::BindOnce(&Picker::Sent, weak_.GetWeakPtr()));
  pending_.pop_front();
  if (!writing_) {
    Retry();
  }
}

void Picker::Sent(SessionStatus status) {
  writing_ = false;
  if (status != SessionStatus::kOk) {
    // Let the reader distinguish sessionDestroyed from an unexpected EOF.
    ClearWork();
    status_->SetText(u"Offline — connection to the server lost.");
    return;
  }
  WriteNext();
}

void Picker::Retry() {
  Close(u"Offline — reconnecting…");
  retry_.Schedule(base::BindOnce(&Picker::Resume, weak_.GetWeakPtr()));
}

void Picker::Resume() {
  connection_ = base::MakeRefCounted<Connection>(reader_);
  reader_->PostTaskAndReplyWithResult(
      FROM_HERE,
      base::BindOnce(&Connection::Resume, connection_,
                     base::UTF16ToUTF8(destination_->GetText()), reconnect_id_),
      base::BindOnce(&Picker::Resumed, weak_.GetWeakPtr()));
}

void Picker::Resumed(Reply reply) {
  if (reply.retry) {
    Retry();
  } else if (reply.reconnect_id.empty()) {
    Close(reply.message);
  } else {
    reconnect_id_ = std::move(reply.reconnect_id);
    writer_ = base::ThreadPool::CreateSequencedTaskRunner({base::MayBlock()});
    ReadPage();
  }
}

void Picker::Close(std::u16string_view message) {
  weak_.InvalidateWeakPtrs();
  if (connection_) {
    connection_->Shutdown();
    connection_.reset();
  }
  ClearWork();
  status_->SetText(message);
}

void Picker::ClearWork() {
  tools_.reset();
  retired_ticket_ = 0;
  inspect_->SetEnabled(false);
  permission_->SetVisible(false);
  ClearFile();
  video_layer_ = 0;
  audio_player_ = -1;
  audio_.Stop();
  pending_.clear();
  misses_ = {};
  requesting_ = false;
  writing_ = last_move_ = false;
  writer_.reset();
  state_ = {};
  tabs_->set_listener(nullptr);
  tabs_->SetVisible(false);
  tabs_->RemoveAllChildViews();
  address_->SetText(u"");
  render_status_.clear();
  return_->SetVisible(true);
  status_->SetMultiLine(true);
  page_->SetControl(0);
  page_->ClearPage();
  ConfirmDestroy(false);
  new_tab_->SetEnabled(false);
  close_tab_->SetEnabled(false);
  takeover_->SetVisible(false);
  destroy_->SetEnabled(false);
  address_->SetReadOnly(true);
  back_->SetEnabled(false);
  forward_->SetEnabled(false);
  reload_->SetEnabled(false);
}

void Picker::ShowState(BrowserState state) {
  retry_.Reset();
  return_->SetVisible(false);
  status_->SetMultiLine(false);
  new_tab_->SetEnabled(state.tabs.size() < kMaxTabs);
  // Views selects the first tab automatically. Keep every real tab clickable.
  if (!state.view && !state.tabs.empty()) {
    state.tabs.insert(state.tabs.begin(), Tab{0, "Choose a tab"});
  }
  bool changed = state_.view != state.view;
  bool authority_changed = changed || state.claim != state_.claim;
  if (state.ticket == retired_ticket_) {
    state.ticket = 0;
  }
  if (authority_changed || state.ticket != state_.ticket) {
    tools_.reset();
  }
  inspect_->SetEnabled(state.ticket > 0);
  if (authority_changed || state.url != state_.url) {
    ClearFile();
  }
  if (authority_changed) {
    video_layer_ = 0;
    audio_player_ = -1;
    audio_.Stop();
    misses_ = {};
    DiscardInput(pending_, changed ? 0 : state.view);
    last_move_ = false;
  }
  if (changed || (authority_changed && state.claim)) {
    page_->ClearPage();
    render_status_ = u"Waiting for page…";
  } else if (authority_changed || state.url != state_.url ||
             (state.loading && !state_.loading)) {
    page_->StopPreview(/*invalidate=*/true);
  }
  tabs_->set_listener(nullptr);
  tabs_->SetVisible(!state.tabs.empty());
  if (tabs_->GetTabCount() > state.tabs.size()) {
    tabs_->RemoveAllChildViews();
  }
  for (size_t i = 0; i < state.tabs.size(); ++i) {
    const Tab& tab = state.tabs[i];
    auto title = tab.title.empty() ? u"Untitled" : base::UTF8ToUTF16(tab.title);
    if (i == tabs_->GetTabCount()) {
      tabs_->AddTab(title, nullptr);
    } else {
      tabs_->GetTabAtIndex(i)->SetTitleText(title);
    }
    if (tab.view == state.view) {
      tabs_->SelectTab(tabs_->GetTabAtIndex(i), false);
    }
  }
  tabs_->set_listener(this);
  GetWidget()->widget_delegate()->SetTitle(
      u"Gallium — " +
      (state.view ? base::UTF8ToUTF16(state.title) : selected_));
  bool observer = state.view && !state.claim;
  close_tab_->SetVisible(!observer);
  close_tab_->SetEnabled(state.claim != 0);
  takeover_->SetVisible(observer);
  takeover_->SetEnabled(observer);
  destroy_->SetEnabled(true);
  back_->SetEnabled(state.claim && state.back);
  forward_->SetEnabled(state.claim && state.forward);
  reload_->SetEnabled(state.claim != 0);
  address_->SetReadOnly(!state.claim);
  if (authority_changed || !address_->HasFocus()) {
    address_->SetText(base::UTF8ToUTF16(state.url));
  }
  if (state.permission_token != state_.permission_token) {
    // Replace the toolbar so prompting never resizes the requesting page.
    confirmation_->SetVisible(false);
    permission_label_->SetText(
        base::UTF8ToUTF16(state.permission_origin) +
        u" requests Window management (virtual display, this document only)");
    bool show = !state.permission_token.empty() &&
                permission_->GetPreferredSize().width() <= work_->width();
    toolbar_->SetVisible(!show);
    permission_->SetVisible(show);
  }
  state_ = std::move(state);
  if (authority_changed) {
    page_->SetControl(state_.claim ? state_.view : 0);
    if (state_.claim) {
      page_->RequestFocus();
    }
  }
}

void Picker::DecidePermission(std::string_view action) {
  if (!permission_->GetVisible() || !GetWidget()->IsActive() ||
      state_.permission_token.empty() ||
      (action == "allow" &&
       permission_->GetPreferredSize().width() > permission_->width())) {
    return;
  }
  permission_->SetVisible(false);
  toolbar_->SetVisible(true);
  Send("permission", base::DictValue()
                         .Set("token", state_.permission_token)
                         .Set("action", action));
}

void Picker::ClearFile() {
  if (dialog_) {
    dialog_->ListenerDestroyed();
    dialog_.reset();
  }
  file_id_ = 0;
  save_path_.clear();
  gesture_ = {};
}

void Picker::FileEvent(FileMessage message) {
  if (message.action == "cancel") {
    if (file_id_ == message.id) {
      ClearFile();
      status_->SetText(u"Transfer cancelled.");
    }
    return;
  }
  if (message.action == "data") {
    if (file_id_ != message.id || save_path_.empty() ||
        file_size_ != message.size) {
      return;
    }
    auto path = std::move(save_path_);
    ClearFile();
    base::ThreadPool::PostTaskAndReplyWithResult(
        FROM_HERE, {base::MayBlock()},
        base::BindOnce(&SaveDownload, std::move(path),
                       std::move(message.bytes)),
        base::BindOnce(&Picker::Saved, weak_.GetWeakPtr()));
    return;
  }
  GURL url(state_.url);
  if (file_id_ || !GetWidget()->IsActive() || gesture_.is_null() ||
      base::TimeTicks::Now() - gesture_ > base::Seconds(5) ||
      !url.SchemeIsHTTPOrHTTPS() ||
      url::Origin::Create(url).Serialize() != message.origin) {
    Send("file",
         base::DictValue().Set("id", message.id).Set("action", "cancel"));
    return;
  }
  gesture_ = {};
  file_id_ = message.id;
  file_size_ = message.size;
  using Dialog = ui::SelectFileDialog;
  dialog_ = Dialog::Create(this, nullptr);
  if (!dialog_) {
    FileSelectionCanceled();
    return;
  }
  std::u16string title =
      file_size_ ? u"Save new file from " : u"Upload one file to ";
  title += base::UTF8ToUTF16(message.origin);
  status_->SetText(title);
  dialog_->SelectFile(
      file_size_ ? Dialog::SELECT_SAVEAS_FILE : Dialog::SELECT_OPEN_FILE, title,
      {}, nullptr, 0, {}, GetWidget()->GetNativeWindow());
}

void Picker::FileSelectionCanceled() {
  int id = file_id_;
  ClearFile();
  if (id) {
    status_->SetText(u"File chooser cancelled or unavailable.");
    Send("file", base::DictValue().Set("id", id).Set("action", "cancel"));
  }
}

void Picker::FileSelected(const ui::SelectedFileInfo& file, int) {
  if (!file_id_ || !dialog_ || !file.local_path.IsAbsolute() ||
      file.local_path != file.file_path) {
    FileSelectionCanceled();
    return;
  }
  dialog_.reset();
  if (file_size_) {
    save_path_ = file.local_path;
    Send("file", base::DictValue().Set("id", file_id_).Set("action", "save"));
    return;
  }
  base::ThreadPool::PostTaskAndReplyWithResult(
      FROM_HERE, {base::MayBlock()},
      base::BindOnce(&ReadUpload, file.local_path),
      base::BindOnce(&Picker::Uploaded, weak_.GetWeakPtr(), file_id_));
}

void Picker::Uploaded(int id, std::optional<base::DictValue> fields) {
  if (id != file_id_) {
    return;
  }
  if (!fields) {
    FileSelectionCanceled();
    status_->SetText(
        u"Choose a readable regular file up to 64 KiB, without symlinks.");
    return;
  }
  ClearFile();
  fields->Set("id", id);
  Send("file", std::move(*fields));
}

void Picker::Saved(bool ok) {
  status_->SetText(
      ok ? u"File saved."
         : u"Save failed. Choose a new local file without symlinks.");
}

void Picker::ReadPage() {
  // One read/raster in flight, independent of the writer.
  reader_->PostTaskAndReplyWithResult(
      FROM_HERE, base::BindOnce(&Connection::NextPage, connection_),
      base::BindOnce(&Picker::Present, weak_.GetWeakPtr()));
}

void Picker::Present(Update update) {
  if (std::holds_alternative<SessionDestroyed>(update)) {
    ReturnToPicker(u"Session destroyed. Connect to choose another session.");
    return;
  }
  if (!writer_) {
    Retry();
    return;
  }
  if (auto* file = std::get_if<FileMessage>(&update)) {
    FileEvent(std::move(*file));
    if (connection_) {
      ReadPage();
    }
    return;
  }
  if (auto* packet = std::get_if<AudioPacket>(&update)) {
    if (video_layer_ == packet->layer && audio_player_ == packet->player &&
        state_.claim && !connection_->ResetPending(state_.view)) {
      audio_.Push(*packet);
    }
    SendFlow(EncodeCommand(state_, "audioAck"));
    if (connection_) {
      ReadPage();
    }
    return;
  }
  if (auto* progress = std::get_if<ImageProgress>(&update)) {
    SendFlow(progress->credit.Encode());
    if (!connection_) {
      return;
    }
    if (!progress->page) {
      ReadPage();
      return;
    }
    auto page = std::move(*progress->page);
    update = std::move(page);
  }
  if (auto* state = std::get_if<BrowserState>(&update)) {
    ShowState(std::move(*state));
  } else if (auto* inspection = std::get_if<Inspection>(&update)) {
    if (tools_ && tools_->open() && inspection->view == state_.view &&
        inspection->claim == state_.claim &&
        inspection->ticket == state_.ticket) {
      tools_->Show(std::move(*inspection));
    }
  } else if (auto* clipboard = std::get_if<ClipboardText>(&update)) {
    page_->ClipboardReply(*clipboard);
  } else {
    auto& result = std::get<PageResult>(update);
    const bool current = result.has_value() && !result->missing_content &&
                         !connection_->ResetPending(state_.view);
    const int video = current ? result->video_layer : 0;
    const int player = current ? result->audio_player : -1;
    if (video != video_layer_ || player != audio_player_) {
      audio_.Stop();
      video_layer_ = video;
      audio_player_ = player;
    }
    if (result.has_value()) {
      if (result->missing_content) {
        render_status_ =
            u"Partial rendering — unavailable content shown in gray.";
      } else if (result->protected_images) {
        render_status_ = u"Partial rendering — protected images hidden.";
      } else {
        render_status_ = result->pending_images ? u"Loading images…" : u"";
      }
      if (!connection_->ResetPending(state_.view)) {
        if (!page_->ShowPage(state_, *result)) {
          Close(u"Invalid page identity — connection closed.");
          return;
        }
        misses_ = std::move(result->misses);
        RequestImages();
      }
    } else {
      misses_ = {};
      page_->ClearPage();
      switch (result.error()) {
        case PageError::kOffline:
          Retry();
          return;
        case PageError::kInvalid:
          Close(u"Invalid server data — connection closed.");
          return;
        case PageError::kNeedReset:
          Send("reset");
          [[fallthrough]];
        case PageError::kWaiting:
          render_status_ = u"Waiting for fresh page…";
          break;
        case PageError::kUnsupported:
          render_status_ = u"Unsupported rendering — cannot display this page.";
          break;
      }
    }
  }
  if (!connection_) {
    return;
  }
  if (!state_.view) {
    status_->SetText(state_.tabs.empty()
                         ? selected_ + u" — No tabs"
                         : u"Previous tab missing — choose a tab.");
  } else {
    status_->SetText(selected_ + (state_.claim ? u" — " : u" — Observer — ") +
                     (state_.loading ? u"Loading… " : u"") +
                     (render_status_.empty() && !state_.loading
                          ? u"Ready"
                          : render_status_));
  }
  ReadPage();
}

BEGIN_METADATA(Picker)
END_METADATA

}  // namespace

void InstallPicker(views::WidgetDelegate& window) {
  window.SetTitle(u"Gallium — Sessions");
  window.SetContentsView(std::make_unique<Picker>(window));
}

}  // namespace gallium
