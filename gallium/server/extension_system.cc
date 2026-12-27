// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "gallium/server/extension_system.h"

#include "base/command_line.h"
#include "base/no_destructor.h"
#include "base/one_shot_event.h"
#include "components/keyed_service/content/browser_context_dependency_manager.h"
#include "components/value_store/value_store_factory.h"
#include "content/public/browser/browser_context.h"
#include "extensions/browser/extension_prefs.h"
#include "extensions/browser/extension_prefs_factory.h"
#include "extensions/browser/extension_registrar.h"
#include "extensions/browser/extension_registry_factory.h"
#include "extensions/browser/extension_system.h"
#include "extensions/browser/extension_system_provider.h"
#include "extensions/browser/extensions_browser_client.h"
#include "extensions/browser/install/crx_install_error.h"
#include "extensions/browser/permissions/permissions_updater.h"
#include "extensions/browser/permissions_manager.h"
#include "extensions/browser/renderer_startup_helper.h"
#include "extensions/browser/user_script_manager.h"
#include "extensions/common/extension.h"
#include "gallium/server/extension_policy.h"

namespace gallium {
namespace {
using namespace extensions;
using content::BrowserContext;

class DevelopmentSystem final : public ExtensionSystem,
                                public ExtensionRegistrar::Delegate {
 public:
  explicit DevelopmentSystem(BrowserContext* context)
      : context_(context), provider_(DevelopmentSnapshot(context->GetPath())) {
    policy_.RegisterProvider(&provider_);
  }

  void InitForRegularProfile(bool enabled) override {
    CHECK(enabled && !context_->IsOffTheRecord() && !is_ready());
    CHECK(ExtensionPrefs::Get(context_));
    CHECK(PermissionsManager::Get(context_));
    CHECK(RendererStartupHelperFactory::GetForBrowserContext(context_));
    // ProcessManager looks up this keyed service during registrar construction.
    ExtensionRegistrar::Get(context_)->Init(
        this, true, base::CommandLine::ForCurrentProcess(),
        context_->GetPath().Append("Extensions"), context_->GetPath());
    scripts_ = std::make_unique<UserScriptManager>(context_);
    ready_.Signal();
  }

  void Shutdown() override {
    scripts_.reset();
    policy_.UnregisterProvider(&provider_);
  }

  const base::OneShotEvent& ready() const override { return ready_; }
  bool is_ready() const override { return ready_.is_signaled(); }
  ManagementPolicy* management_policy() override { return &policy_; }
  UserScriptManager* user_script_manager() override { return scripts_.get(); }
  ExtensionService* extension_service() override { return nullptr; }
  ServiceWorkerManager* service_worker_manager() override { return nullptr; }
  StateStore* state_store() override { return nullptr; }
  StateStore* rules_store() override { return nullptr; }
  StateStore* dynamic_user_scripts_store() override { return nullptr; }
  scoped_refptr<value_store::ValueStoreFactory> store_factory() override {
    return nullptr;
  }
  QuotaService* quota_service() override { return nullptr; }
  AppSorting* app_sorting() override { return nullptr; }
  ContentVerifier* content_verifier() override { return nullptr; }
  void InstallUpdate(const ExtensionId&,
                     const std::string&,
                     const base::FilePath&,
                     bool,
                     InstallUpdateCallback callback) override {
    std::move(callback).Run(
        CrxInstallError(CrxInstallErrorType::DECLINED,
                        CrxInstallErrorDetail::DISALLOWED_BY_POLICY));
  }
  void PerformActionBasedOnOmahaAttributes(const ExtensionId&,
                                           const base::DictValue&) override {}

  void OnExtensionInstalled(const Extension* extension,
                            const syncer::StringOrdinal& ordinal,
                            int flags,
                            base::DictValue rules) override {
    CHECK(policy_.UserMayLoad(extension));
    ExtensionRegistrar::Get(context_)->AddNewOrUpdatedExtension(
        extension, flags, ordinal, {}, std::move(rules));
  }
  base::flat_set<int> GetDisableReasonsOnInstalled(const Extension* extension,
                                                   int) override {
    return ExtensionRegistrar::Get(context_)->GetDisableReasonsOnInstalled(
        extension);
  }
  void PreAddExtension(const Extension* extension, const Extension*) override {
    CHECK(policy_.UserMayLoad(extension));
  }
  bool CanEnableExtension(const Extension* extension) override {
    return policy_.UserMayLoad(extension);
  }
  bool CanDisableExtension(const Extension*) override { return true; }
  void GrantActivePermissions(const Extension* extension) override {
    CHECK(policy_.UserMayLoad(extension));
    PermissionsUpdater(context_).GrantActivePermissions(extension);
  }
  void OnAddNewOrUpdatedExtension(const Extension*) override {}
  void PostActivateExtension(scoped_refptr<const Extension>) override {}
  void PostDeactivateExtension(scoped_refptr<const Extension>) override {}
  void PreUninstallExtension(scoped_refptr<const Extension>) override {
    NOTREACHED();
  }
  void PostUninstallExtension(scoped_refptr<const Extension>,
                              base::OnceClosure) override {
    NOTREACHED();
  }
  void LoadExtensionForReload(const ExtensionId&,
                              const base::FilePath&) override {
    NOTREACHED();
  }
  void LoadExtensionForReloadWithQuietFailure(const ExtensionId&,
                                              const base::FilePath&) override {
    NOTREACHED();
  }
  void ShowExtensionDisabledError(const Extension*, bool) override {
    LOG(ERROR) << "Gallium development extension disabled";
  }
  void UpdateExternalExtensionAlert() override {}

 private:
  const raw_ptr<BrowserContext> context_;
  DevelopmentExtensionPolicy provider_;
  ManagementPolicy policy_;
  base::OneShotEvent ready_;
  std::unique_ptr<UserScriptManager> scripts_;
};

class SystemProvider final : public ExtensionSystemProvider {
 public:
  SystemProvider()
      : ExtensionSystemProvider(
            "GalliumDevelopmentSystem",
            BrowserContextDependencyManager::GetInstance()) {
    DependsOn(ExtensionPrefsFactory::GetInstance());
    DependsOn(ExtensionRegistryFactory::GetInstance());
    DependsOn(RendererStartupHelperFactory::GetInstance());
  }
  ExtensionSystem* GetForBrowserContext(BrowserContext* context) override {
    return static_cast<DevelopmentSystem*>(
        GetServiceForBrowserContext(context, true));
  }
  BrowserContext* GetBrowserContextToUse(
      BrowserContext* context) const override {
    return ExtensionsBrowserClient::Get()->GetContextForOriginalOnly(context);
  }
  std::unique_ptr<KeyedService> BuildServiceInstanceForBrowserContext(
      BrowserContext* context) const override {
    return std::make_unique<DevelopmentSystem>(context);
  }
};
}  // namespace

base::FilePath DevelopmentSnapshot(const base::FilePath& profile) {
  return profile.Append("GalliumDevelopmentExtension");
}

extensions::ExtensionSystemProvider* GetSystemProvider() {
  static base::NoDestructor<SystemProvider> provider;
  return provider.get();
}
}  // namespace gallium
