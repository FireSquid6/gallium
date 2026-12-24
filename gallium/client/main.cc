// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include <memory>
#include <utility>

#include "base/run_loop.h"
#include "content/public/app/content_main.h"
#include "content/shell/app/shell_main_delegate.h"
#include "content/shell/browser/shell.h"
#include "content/shell/browser/shell_browser_main_parts.h"
#include "content/shell/browser/shell_content_browser_client.h"
#include "content/shell/browser/shell_platform_delegate.h"
#include "gallium/client/picker.h"
#include "ui/views/widget/widget.h"
#include "ui/views/widget/widget_delegate.h"

namespace gallium {

class MainParts final : public content::ShellBrowserMainParts {
 public:
  int PreMainMessageLoopRun() override {
    // Use the shell's Aura/Ozone setup without its local page or DevTools
    // listener.
    InitializeBrowserContexts();
    content::Shell::Initialize(CreateShellPlatformDelegate());
    return 0;
  }

  void WillRunMainMessageLoop(std::unique_ptr<base::RunLoop>& loop) override {
    delegate_ = std::make_unique<views::WidgetDelegate>();
    delegate_->SetCanResize(true);
    delegate_->RegisterWindowClosingCallback(loop->QuitClosure());
    InstallPicker(*delegate_);
    views::Widget::InitParams params(
        views::Widget::InitParams::CLIENT_OWNS_WIDGET);
    params.delegate = delegate_.get();
    params.bounds = gfx::Rect(520, 560);
    params.wm_class_class = "gallium";
    params.wm_class_name = "gallium";
    window_ = std::make_unique<views::Widget>();
    window_->Init(std::move(params));
    window_->Show();
  }

  void PostMainMessageLoopRun() override {
    window_.reset();
    delegate_.reset();
    content::Shell::Shutdown();
    ShellBrowserMainParts::PostMainMessageLoopRun();
  }

 private:
  std::unique_ptr<views::WidgetDelegate> delegate_;
  std::unique_ptr<views::Widget> window_;
};

class BrowserClient final : public content::ShellContentBrowserClient {
 public:
  std::unique_ptr<content::BrowserMainParts> CreateBrowserMainParts(
      bool) override {
    auto parts = std::make_unique<MainParts>();
    set_browser_main_parts(parts.get());
    return parts;
  }
};

class MainDelegate final : public content::ShellMainDelegate {
 public:
  content::ContentBrowserClient* CreateContentBrowserClient() override {
    browser_client_ = std::make_unique<BrowserClient>();
    return browser_client_.get();
  }
};

}  // namespace gallium

int main(int argc, const char** argv) {
  gallium::MainDelegate delegate;
  content::ContentMainParams params(&delegate);
  params.argc = argc;
  params.argv = argv;
  return content::ContentMain(std::move(params));
}
