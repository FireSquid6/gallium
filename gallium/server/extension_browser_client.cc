// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "gallium/server/extension_browser_client.h"

#include "base/files/file_path_watcher.h"
#include "base/files/file_util.h"
#include "base/functional/bind.h"
#include "base/logging.h"
#include "base/strings/utf_string_conversions.h"
#include "base/task/bind_post_task.h"
#include "base/task/thread_pool.h"
#include "base/threading/sequence_bound.h"
#include "components/crx_file/id_util.h"
#include "components/keyed_service/content/browser_context_dependency_manager.h"
#include "components/pref_registry/pref_registry_syncable.h"
#include "components/prefs/pref_service.h"
#include "components/prefs/pref_service_factory.h"
#include "components/user_prefs/user_prefs.h"
#include "content/public/browser/browser_context.h"
#include "content/public/browser/web_contents.h"
#include "content/public/browser/web_contents_user_data.h"
#include "extensions/browser/api/runtime/runtime_api_delegate.h"
#include "extensions/browser/extension_frame_host.h"
#include "extensions/browser/extension_host_delegate.h"
#include "extensions/browser/extension_management_client.h"
#include "extensions/browser/extension_prefs.h"
#include "extensions/browser/extension_registrar.h"
#include "extensions/browser/extension_registrar_factory.h"
#include "extensions/browser/extension_registry.h"
#include "extensions/browser/extension_system.h"
#include "extensions/browser/extension_user_script_loader.h"
#include "extensions/browser/extension_web_contents_observer.h"
#include "extensions/browser/extensions_browser_client.h"
#include "extensions/browser/kiosk/kiosk_delegate.h"
#include "extensions/browser/load_error_reporter.h"
#include "extensions/browser/permissions_manager.h"
#include "extensions/browser/process_manager_delegate.h"
#include "extensions/browser/safe_browsing_delegate.h"
#include "extensions/browser/screenshot_access.h"
#include "extensions/browser/unpacked_installer.h"
#include "extensions/browser/user_script_manager.h"
#include "extensions/common/extension.h"
#include "extensions/common/mojom/extra_response_data.mojom.h"
#include "extensions/common/mojom/message_port.mojom.h"
#include "extensions/common/mojom/response_wrapper.mojom.h"
#include "extensions/common/permissions/permission_set.h"
#include "gallium/server/extension_policy.h"
#include "gallium/server/extension_system.h"
#include "net/http/http_response_headers.h"

namespace gallium {
namespace {
using namespace extensions;
using content::BrowserContext;
using content::WebContents;

// Static scripts need neither extension functions nor message ports. Drop the
// endpoints here, before the default host can dispatch to other services.
class StaticScriptHost final : public ExtensionFrameHost {
 public:
  using ExtensionFrameHost::ExtensionFrameHost;
  using Port = mojo::PendingAssociatedRemote<mojom::MessagePort>;
  using Host = mojo::PendingAssociatedReceiver<mojom::MessagePortHost>;
  void Request(mojom::RequestParamsPtr, RequestCallback reply) override {
    std::move(reply).Run(false,
                         mojom::ResponseWrapper::NewList(base::ListValue()),
                         "Extension APIs are disabled", nullptr);
  }
  void OpenChannelToExtension(mojom::ExternalConnectionInfoPtr,
                              mojom::ChannelType,
                              const std::string&,
                              const PortId&,
                              Port,
                              Host) override {}
  void OpenChannelToNativeApp(const std::string&,
                              const PortId&,
                              Port,
                              Host) override {}
  void OpenChannelToTab(int32_t,
                        int32_t,
                        const std::optional<std::string>&,
                        mojom::ChannelType,
                        const std::string&,
                        const PortId&,
                        Port,
                        Host) override {}
  void OpenChannelToDriver(const PortId&, Port, Host) override {}
  void IncrementLazyKeepaliveCount() override {}
  void DecrementLazyKeepaliveCount() override {}
  void AppWindowReady() override {}
};

class PageObserver final : public ExtensionWebContentsObserver,
                           public content::WebContentsUserData<PageObserver> {
 public:
  explicit PageObserver(WebContents* page)
      : ExtensionWebContentsObserver(page), WebContentsUserData(*page) {}
  std::unique_ptr<ExtensionFrameHost> CreateExtensionFrameHost(
      WebContents* page) override {
    return std::make_unique<StaticScriptHost>(page);
  }
  WEB_CONTENTS_USER_DATA_KEY_DECL();
};
WEB_CONTENTS_USER_DATA_KEY_IMPL(PageObserver);

class NoKiosk final : public KioskDelegate {
 public:
  bool IsAutoLaunchedKioskApp(const ExtensionId&) const override {
    return false;
  }
};

// This profile-local control can only revoke access. Arm before the first
// navigation, then check for an existing request to avoid missing a disable.
class DisableWatch {
 public:
  DisableWatch(const base::FilePath& path,
               base::RepeatingCallback<void(bool)> notify) {
    bool watching =
        watcher_.Watch(path, base::FilePathWatcher::Type::kNonRecursive,
                       base::BindRepeating(
                           [](base::RepeatingCallback<void(bool)> notify,
                              const base::FilePath& path, bool error) {
                             notify.Run(error || base::PathExists(path));
                           },
                           notify));
    notify.Run(!watching || base::PathExists(path));
  }

 private:
  base::FilePathWatcher watcher_;
};

class NoBackgroundPages final : public ProcessManagerDelegate {
 public:
  bool AreBackgroundPagesAllowedForContext(BrowserContext*) const override {
    return false;
  }
  bool IsExtensionBackgroundPageAllowed(BrowserContext*,
                                        const Extension&) const override {
    return false;
  }
  bool DeferCreatingStartupBackgroundHosts(BrowserContext*) const override {
    return true;
  }
};

class Management final : public ExtensionManagementClient {
 public:
  explicit Management(const base::FilePath& path)
      : id_(crx_file::id_util::GenerateIdForPath(path)) {}
  bool UpdatesFromWebstore(const Extension&) override { return false; }
  bool IsInstallationExplicitlyAllowed(const ExtensionId& id) override {
    return id == id_;
  }
  bool IsInstallationExplicitlyBlocked(const ExtensionId& id) override {
    return id != id_;
  }
  bool IsForceInstalledInLowTrustEnvironment(const Extension&) override {
    return false;
  }
  const URLPatternSet& GetPolicyBlockedHosts(const Extension*) override {
    return empty_;
  }
  const URLPatternSet& GetPolicyAllowedHosts(const Extension*) override {
    return empty_;
  }
  bool UsesDefaultPolicyHostRestrictions(const Extension*) override {
    return true;
  }
  // UnpackedInstaller checks this global gate before reading the manifest.
  // ManagementPolicy checks the exact path, manifest and grants before install.
  bool BlocklistedByDefault() const override { return false; }
  GURL GetEffectiveUpdateURL(const Extension&) override { return {}; }
  bool IsAllowedManifestType(Manifest::Type type,
                             const std::string& id) const override {
    return id == id_ && type == Manifest::Type::kExtension;
  }
  ManagedInstallationMode GetInstallationMode(
      const Extension* extension) override {
    return GetInstallationMode(extension->id(), {});
  }
  ManagedInstallationMode GetInstallationMode(const ExtensionId& id,
                                              const std::string& url) override {
    return id == id_ && url.empty() ? ManagedInstallationMode::kAllowed
                                    : ManagedInstallationMode::kBlocked;
  }
  const std::string BlockedInstallMessage(const ExtensionId&) override {
    return "Not approved by Gallium";
  }
  bool IsPermissionSetAllowed(const Extension* extension,
                              const PermissionSet& perms) override {
    return IsPermissionSetAllowed(extension->id(), {}, perms);
  }
  bool IsPermissionSetAllowed(const ExtensionId& id,
                              const std::string& url,
                              const PermissionSet& perms) override {
    return id == id_ && url.empty() &&
           (perms.IsEmpty() || HasOnlyDevelopmentPermissions(perms));
  }

 private:
  const ExtensionId id_;
  const URLPatternSet empty_;
};

// Context user data outlives HeadlessBrowserContextImpl's keyed-service
// teardown.
class BrowserExtensions final : public ExtensionsBrowserClient,
                                public base::SupportsUserData::Data {
 public:
  BrowserExtensions(BrowserContext* context,
                    base::OnceCallback<void(bool)> ready)
      : context_(context),
        management_(DevelopmentSnapshot(context->GetPath())),
        ready_(std::move(ready)) {}
  ~BrowserExtensions() override { ExtensionsBrowserClient::Set(nullptr); }

  void Init() override {
    CHECK(!ExtensionsBrowserClient::Get());
    ExtensionsBrowserClient::Set(this);
    GetSystemProvider();
    ExtensionRegistrarFactory::GetInstance();
    UnpackedInstaller::EnsureShutdownNotifierFactoryBuilt();
    PermissionsManager::GetFactory();
    auto registry = base::MakeRefCounted<user_prefs::PrefRegistrySyncable>();
    ExtensionPrefs::RegisterProfilePrefs(registry.get());
    PermissionsManager::RegisterProfilePrefs(registry.get());
    BrowserContextDependencyManager::GetInstance()
        ->RegisterProfilePrefsForServices(registry.get());
    PrefServiceFactory factory;
    factory.SetUserPrefsFile(
        context_->GetPath().Append(kExtensionPreferences),
        base::ThreadPool::CreateSequencedTaskRunner(
            {base::MayBlock(), base::TaskShutdownBehavior::BLOCK_SHUTDOWN})
            .get());
    factory.set_async(true);
    prefs_ = factory.Create(std::move(registry));
    user_prefs::UserPrefs::Set(context_, prefs_.get());
    if (prefs_->GetInitializationStatus() ==
        PrefService::INITIALIZATION_STATUS_WAITING) {
      prefs_->AddPrefInitObserver(
          base::BindOnce(&BrowserExtensions::OnPrefs, weak_.GetWeakPtr()));
    } else {
      OnPrefs(prefs_->GetInitializationStatus() !=
              PrefService::INITIALIZATION_STATUS_ERROR);
    }
  }
  void OnPrefs(bool success) {
    if (!success || prefs_->GetInitializationStatus() ==
                        PrefService::INITIALIZATION_STATUS_ERROR) {
      LOG(ERROR) << "Cannot load Gallium extension preferences";
      std::move(ready_).Run(false);
      return;
    }
    auto* system = ExtensionSystem::Get(context_);
    system->InitForRegularProfile(true);
    CHECK(system->is_ready());
    LoadErrorReporter::Init(false);
    auto installer = UnpackedInstaller::Create(context_);
    installer->set_require_modern_manifest_version(true);
    installer->set_allow_file_access(false);
    installer->set_allow_incognito_access(false);
    installer->set_be_noisy_on_failure(false);
    installer->set_completion_callback(
        base::BindOnce(&BrowserExtensions::OnInstalled, weak_.GetWeakPtr()));
    installer->Load(DevelopmentSnapshot(context_->GetPath()));
  }
  void OnInstalled(const Extension* extension,
                   const base::FilePath& path,
                   const std::u16string& error) {
    if (!extension) {
      LOG(ERROR) << "Cannot install Gallium development extension: "
                 << base::UTF16ToUTF8(error);
      std::move(ready_).Run(false);
      return;
    }
    CHECK(ExtensionSystem::Get(context_)->management_policy()->UserMayLoad(
        extension));
    installed_ = extension->id();
    if (ExtensionPrefs::Get(context_)->IsExtensionDisabled(installed_)) {
      CHECK(ExtensionRegistry::Get(context_)->disabled_extensions().Contains(
          installed_));
      LOG(INFO) << "Gallium extension disabled: " << installed_;
      std::move(ready_).Run(true);
      return;
    }
    CHECK(IsExtensionEnabled(installed_, context_));
    LOG(INFO) << "Gallium extension installed: " << installed_
              << " path=" << path;
  }
  void SignalContentScriptsLoaded(BrowserContext* context) override {
    CHECK(context == context_ && IsExtensionEnabled(installed_, context));
    auto* loader = ExtensionSystem::Get(context)
                       ->user_script_manager()
                       ->GetUserScriptLoaderForExtension(installed_);
    CHECK(loader->initial_load_complete() && loader->HasLoadedScripts());
    LOG(INFO) << "Gallium content scripts ready: " << installed_;
    watch_.emplace(
        base::ThreadPool::CreateSequencedTaskRunner({base::MayBlock()}),
        context_->GetPath().Append("DisableGalliumExtension"),
        base::BindPostTaskToCurrentDefault(base::BindRepeating(
            &BrowserExtensions::OnDisableRequest, weak_.GetWeakPtr())));
  }
  void OnDisableRequest(bool disable) {
    if (context_->ShutdownStarted()) {
      return;
    }
    if (disable && IsExtensionEnabled(installed_, context_)) {
      ExtensionRegistrar::Get(context_)->DisableExtension(
          installed_, {disable_reason::DISABLE_USER_ACTION});
      CHECK(ExtensionRegistry::Get(context_)->disabled_extensions().Contains(
          installed_));
      CHECK(ExtensionPrefs::Get(context_)->IsExtensionDisabled(installed_));
      watch_.Reset();
      prefs_->CommitPendingWrite(base::BindOnce(
          [](ExtensionId id) {
            LOG(INFO) << "Gallium extension unloaded; disable write completed: "
                      << id;
          },
          installed_));
    }
    if (ready_) {
      std::move(ready_).Run(true);
    }
  }
  bool IsShuttingDown() override { return context_->ShutdownStarted(); }
  bool IsValidContext(void* context) override { return context == context_; }
  bool IsSameContext(BrowserContext* first, BrowserContext* second) override {
    return first == context_ && second == context_;
  }
  bool AreExtensionsDisabled(const base::CommandLine&,
                             BrowserContext* context) override {
    return !IsValidContext(context);
  }
  bool AreExtensionsDisabledForContext(BrowserContext* context) override {
    return !IsValidContext(context);
  }
  bool CanUseNonComponentExtensions(BrowserContext* context) override {
    return IsValidContext(context);
  }
  BrowserContext* GetOriginalContext(BrowserContext* context) override {
    return IsValidContext(context) ? context : nullptr;
  }
  BrowserContext* GetContextRedirectedToOriginal(
      BrowserContext* context) override {
    return GetOriginalContext(context);
  }
  BrowserContext* GetContextRedirectedToOriginalWithoutAshInternals(
      BrowserContext* context) override {
    return GetOriginalContext(context);
  }
  BrowserContext* GetContextOwnInstance(BrowserContext* context) override {
    return GetOriginalContext(context);
  }
  BrowserContext* GetContextForOriginalOnly(BrowserContext* context) override {
    return GetOriginalContext(context);
  }
  bool HasOffTheRecordContext(BrowserContext*) override { return false; }
  BrowserContext* GetOffTheRecordContext(BrowserContext*) override {
    return nullptr;
  }
  bool IsGuestSession(BrowserContext*) const override { return false; }
  bool IsExtensionIncognitoEnabled(const ExtensionId&,
                                   BrowserContext*) const override {
    return false;
  }
  bool IsExtensionIncognitoEnabled(const Extension*,
                                   BrowserContext*) const override {
    return false;
  }
  bool CanExtensionCrossIncognito(const Extension*,
                                  BrowserContext*) const override {
    return false;
  }
  BrowserContextLifetimeTracker* GetBrowserContextLifetimeTracker() override {
    return nullptr;
  }
  base::FilePath GetBundleResourcePath(const network::ResourceRequest&,
                                       const base::FilePath&,
                                       int*) const override {
    return {};
  }
  void LoadResourceFromResourceBundle(
      const network::ResourceRequest&,
      mojo::PendingReceiver<network::mojom::URLLoader>,
      const base::FilePath&,
      int,
      scoped_refptr<net::HttpResponseHeaders>,
      mojo::PendingRemote<network::mojom::URLLoaderClient>,
      BrowserContext*) override {
    NOTREACHED();
  }
  bool AllowCrossRendererResourceLoad(const network::ResourceRequest&,
                                      network::mojom::RequestDestination,
                                      ui::PageTransition,
                                      content::ChildProcessId,
                                      bool,
                                      const Extension*,
                                      const ExtensionSet&,
                                      const ProcessMap&,
                                      const GURL&) override {
    return false;
  }
  void GetEarlyExtensionPrefsObservers(
      BrowserContext*,
      std::vector<EarlyExtensionPrefsObserver*>*) const override {}
  ProcessManagerDelegate* GetProcessManagerDelegate() const override {
    return &background_;
  }
  mojo::PendingRemote<network::mojom::URLLoaderFactory>
  GetControlledFrameEmbedderURLLoader(const url::Origin&,
                                      content::FrameTreeNodeId,
                                      BrowserContext*) override {
    return {};
  }
  std::unique_ptr<ExtensionHostDelegate> CreateExtensionHostDelegate()
      override {
    NOTREACHED();
  }
  bool DidVersionUpdate(BrowserContext*) override { return false; }
  void PermitExternalProtocolHandler() override {}
  bool IsInDemoMode() override { return false; }
  bool IsScreensaverInDemoMode(const std::string&) override { return false; }
  bool IsRunningInForcedAppMode() override { return false; }
  bool IsAppModeForcedForApp(const ExtensionId&) override { return false; }
  bool IsLoggedInAsPublicAccount() override { return false; }
  ExtensionSystemProvider* GetExtensionSystemFactory() override {
    return GetSystemProvider();
  }
  ExtensionManagementClient* GetExtensionManagementClient(
      BrowserContext* context) override {
    return IsValidContext(context) ? &management_ : nullptr;
  }
  void RegisterBrowserInterfaceBindersForFrame(
      mojo::BinderMapWithContext<content::RenderFrameHost*>*,
      content::RenderFrameHost*,
      const Extension*) const override {}
  std::unique_ptr<RuntimeAPIDelegate> CreateRuntimeAPIDelegate(
      BrowserContext*) const override {
    return nullptr;
  }
  const ComponentExtensionResourceManager*
  GetComponentExtensionResourceManager() override {
    return nullptr;
  }
  void BroadcastEventToRenderers(events::HistogramValue,
                                 const std::string&,
                                 scoped_refptr<const EventArgs>,
                                 bool) override {}
  ExtensionCache* GetExtensionCache() override { return nullptr; }
  bool IsBackgroundUpdateAllowed() override { return false; }
  bool IsMinBrowserVersionSupported(const std::string&) override {
    return false;
  }
  void CreateExtensionWebContentsObserver(WebContents* page) override {
    CHECK(IsValidContext(page->GetBrowserContext()));
    PageObserver::CreateForWebContents(page);
    PageObserver::FromWebContents(page)->Initialize();
  }
  ExtensionWebContentsObserver* GetExtensionWebContentsObserver(
      WebContents* page) override {
    return PageObserver::FromWebContents(page);
  }
  KioskDelegate* GetKioskDelegate() override { return &kiosk_; }
  SafeBrowsingDelegate* GetSafeBrowsingDelegate() override {
    return &safe_browsing_;
  }
  std::string GetApplicationLocale() override { return "en-US"; }
  bool IsApiAllowedForExtension(BrowserContext*,
                                const Extension&,
                                std::string_view) const override {
    return false;
  }
  base::expected<void, ScreenshotAccessError> IsScreenshotRestricted(
      WebContents*) const override {
    return base::unexpected(ScreenshotAccessError::kDisabledByPreferences);
  }
  void CanInstallExtensionByPolicy(
      BrowserContext* context,
      const ExtensionId& id,
      const base::Version&,
      base::OnceCallback<void(bool, std::u16string)> callback) override {
    std::move(callback).Run(IsValidContext(context) &&
                                management_.IsInstallationExplicitlyAllowed(id),
                            {});
  }
  bool IsExtensionEnabled(const ExtensionId& id,
                          BrowserContext* context) const override {
    return context == context_ &&
           ExtensionRegistry::Get(context)->enabled_extensions().Contains(id);
  }

 private:
  const raw_ptr<BrowserContext> context_;
  Management management_;
  mutable NoBackgroundPages background_;
  SafeBrowsingDelegate safe_browsing_;
  std::unique_ptr<PrefService> prefs_;
  NoKiosk kiosk_;
  base::SequenceBound<DisableWatch> watch_;
  ExtensionId installed_;
  base::OnceCallback<void(bool)> ready_;
  base::WeakPtrFactory<BrowserExtensions> weak_{this};
};

void OnVerified(base::WeakPtr<BrowserContext> context,
                base::OnceCallback<void(bool)> ready,
                bool valid) {
  if (!context) {
    return;
  }
  if (!valid) {
    LOG(ERROR) << "Invalid Gallium development extension snapshot or profile";
    std::move(ready).Run(false);
    return;
  }
  static const int key = 0;
  auto client =
      std::make_unique<BrowserExtensions>(context.get(), std::move(ready));
  auto* browser = client.get();
  context->SetUserData(&key, std::move(client));
  browser->Init();
}
}  // namespace

void StartDevelopmentExtensions(content::BrowserContext* context,
                                base::OnceCallback<void(bool)> ready) {
  CHECK(!context->IsOffTheRecord());
  base::ThreadPool::PostTaskAndReplyWithResult(
      FROM_HERE, {base::MayBlock()},
      base::BindOnce(&VerifyDevelopmentSnapshot,
                     DevelopmentSnapshot(context->GetPath())),
      base::BindOnce(&OnVerified, context->GetWeakPtr(), std::move(ready)));
}
}  // namespace gallium
