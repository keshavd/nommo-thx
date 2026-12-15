#include "NommoRouting.hpp"

#import <AppKit/AppKit.h>
#import <ServiceManagement/ServiceManagement.h>

#include <csignal>
#include <cstdio>
#include <memory>
#include <string_view>

namespace {

constexpr auto media_output = kAudioHardwarePropertyDefaultOutputDevice;
constexpr auto system_output = kAudioHardwarePropertyDefaultSystemOutputDevice;
NSString* const Enabled = @"PlaybackEnabled";
NSString* const Layout = @"InputLayout";
NSString* const Managed = @"ManagedOutputUID";
NSString* const PreviousMedia = @"PreviousMediaOutputUID";
NSString* const PreviousSystem = @"PreviousSystemOutputUID";

NSUserDefaults* settings() { return NSUserDefaults.standardUserDefaults; }

std::string text(NSString* value) { return value.UTF8String ?: ""; }

std::filesystem::path assets_directory() {
    return std::filesystem::path(text(NSHomeDirectory())) / "Library/Application Support/Nommo THX";
}

void restore_output(AudioObjectPropertySelector selector, const std::string& managed, NSString* old_key) {
    const auto current = nommo::default_output(selector);
    const auto current_uid = nommo::device_uid(current);
    if (current != kAudioObjectUnknown && current_uid != managed) return;
    const auto previous = text([settings() stringForKey:old_key]);
    auto replacement = nommo::find_device(previous);
    if (replacement == kAudioObjectUnknown || current == replacement) replacement = nommo::find_builtin_output();
    if (replacement != kAudioObjectUnknown && replacement != current) nommo::set_default_output(selector, replacement);
}

void restore_outputs() {
    const auto managed = text([settings() stringForKey:Managed]);
    if (managed.empty()) return;
    restore_output(media_output, managed, PreviousMedia);
    restore_output(system_output, managed, PreviousSystem);
    [settings() removeObjectForKey:Managed];
    [settings() removeObjectForKey:PreviousMedia];
    [settings() removeObjectForKey:PreviousSystem];
}

void route_outputs(const nommo::InputLayout& layout) {
    const auto destination = nommo::find_device(layout.device_uid);
    if (destination == kAudioObjectUnknown) throw std::runtime_error("Restart macOS to load the Nommo virtual outputs");
    const auto current = nommo::device_uid(nommo::default_output(media_output));
    const auto alerts = nommo::device_uid(nommo::default_output(system_output));
    [settings() setObject:@(layout.device_uid) forKey:Managed];
    [settings() setObject:@(current.c_str()) forKey:PreviousMedia];
    [settings() setObject:@(alerts.c_str()) forKey:PreviousSystem];
    try {
        nommo::set_default_output(media_output, destination);
        nommo::set_default_output(system_output, destination);
    } catch (...) {
        restore_outputs();
        throw;
    }
}

} // namespace

@interface NommoSettings : NSObject <NSApplicationDelegate>
@end

@implementation NommoSettings {
    NSStatusItem* _item;
    NSMenuItem* _status;
    NSMenuItem* _toggle;
    NSMenuItem* _login;
    NSMenu* _layouts;
    NSTimer* _monitor;
    dispatch_source_t _termination;
    std::unique_ptr<nommo::PlaybackRoute> _route;
    AudioObjectID _speaker;
}

- (void)applicationDidFinishLaunching:(NSNotification*)notification {
    (void)notification;
    _item = [NSStatusBar.systemStatusBar statusItemWithLength:NSVariableStatusItemLength];
    _item.button.title = @"Nommo THX";
    NSMenu* menu = [[NSMenu alloc] initWithTitle:@"Nommo THX"];
    _status = [menu addItemWithTitle:@"Starting" action:nil keyEquivalent:@""];
    _toggle = [menu addItemWithTitle:@"Enable spatial audio" action:@selector(toggle:) keyEquivalent:@""];
    _toggle.target = self;
    NSMenuItem* input = [menu addItemWithTitle:@"Input layout" action:nil keyEquivalent:@""];
    _layouts = [[NSMenu alloc] initWithTitle:@"Input layout"];
    for (std::size_t i = 0; i < nommo::layouts.size(); ++i) {
        const auto& layout = nommo::layouts[i];
        NSMenuItem* row = [_layouts addItemWithTitle:@(layout.label) action:@selector(selectLayout:) keyEquivalent:@""];
        row.target = self;
        row.tag = i;
    }
    input.submenu = _layouts;
    _login = [menu addItemWithTitle:@"Launch at login" action:@selector(toggleLogin:) keyEquivalent:@""];
    _login.target = self;
    NSMenuItem* assets = [menu addItemWithTitle:@"Open profile folder" action:@selector(openAssets:) keyEquivalent:@""];
    assets.target = self;
    [menu addItem:NSMenuItem.separatorItem];
    NSMenuItem* quit = [menu addItemWithTitle:@"Quit Nommo THX" action:@selector(terminate:) keyEquivalent:@"q"];
    quit.target = NSApp;
    _item.menu = menu;
    _speaker = kAudioObjectUnknown;

    std::signal(SIGTERM, SIG_IGN);
    _termination = dispatch_source_create(DISPATCH_SOURCE_TYPE_SIGNAL, SIGTERM, 0, dispatch_get_main_queue());
    dispatch_source_set_event_handler(_termination, ^{ [NSApp terminate:nil]; });
    dispatch_resume(_termination);
    _monitor = [NSTimer scheduledTimerWithTimeInterval:2 target:self selector:@selector(updateRoute:)
                                             userInfo:nil repeats:YES];
    [self updateRoute:nil];
}

- (void)applicationWillTerminate:(NSNotification*)notification {
    (void)notification;
    [_monitor invalidate];
    try {
        restore_outputs();
    } catch (const std::exception& error) {
        NSLog(@"Restore Nommo audio outputs: %s", error.what());
    }
    _route.reset();
}

- (void)toggle:(id)sender {
    (void)sender;
    [settings() setBool:![settings() boolForKey:Enabled] forKey:Enabled];
    [self updateRoute:nil];
}

- (void)selectLayout:(NSMenuItem*)item {
    [settings() setInteger:item.tag forKey:Layout];
    try {
        restore_outputs();
    } catch (const std::exception& error) {
        _status.title = @(error.what());
        return;
    }
    _route.reset();
    [self updateRoute:nil];
}

- (void)toggleLogin:(id)sender {
    (void)sender;
    SMAppService* service = SMAppService.mainAppService;
    NSError* error = nil;
    BOOL ok = service.status == SMAppServiceStatusEnabled ? [service unregisterAndReturnError:&error]
                                                         : [service registerAndReturnError:&error];
    if (!ok) {
        NSAlert* alert = [NSAlert alertWithError:error];
        [alert runModal];
    }
    [self updateRoute:nil];
}

- (void)openAssets:(id)sender {
    (void)sender;
    const auto path = assets_directory().string();
    auto* url = [NSURL fileURLWithPath:@(path.c_str()) isDirectory:YES];
    [NSFileManager.defaultManager createDirectoryAtURL:url withIntermediateDirectories:YES attributes:nil error:nullptr];
    [NSWorkspace.sharedWorkspace openURL:url];
}

- (void)updateRoute:(NSTimer*)timer {
    (void)timer;
    const auto selected = [settings() integerForKey:Layout];
    const auto index = selected >= 0 && static_cast<std::size_t>(selected) < nommo::layouts.size()
        ? static_cast<std::size_t>(selected) : 0;
    const auto& layout = nommo::layouts[index];
    for (NSMenuItem* row in _layouts.itemArray) row.state = row.tag == index ? NSControlStateValueOn : NSControlStateValueOff;
    _login.state = SMAppService.mainAppService.status == SMAppServiceStatusEnabled ? NSControlStateValueOn : NSControlStateValueOff;
    bool enabled = [settings() boolForKey:Enabled];
    try {
        const auto candidate = enabled ? nommo::find_nommo_output() : kAudioObjectUnknown;
        if (_route && candidate == _speaker && enabled &&
            nommo::device_uid(nommo::default_output(media_output)) != layout.device_uid) {
            [settings() setBool:NO forKey:Enabled];
            enabled = false;
        }
        if (!_route || !enabled || candidate != _speaker || !_route->healthy()) {
            restore_outputs();
            _route.reset();
            if (!enabled) {
                _status.title = @"Spatial audio disabled";
            } else if (candidate == kAudioObjectUnknown) {
                _status.title = @"Connect the Nommo V2 X by USB";
            } else {
                if (nommo::find_device(layout.device_uid) == kAudioObjectUnknown) {
                    throw std::runtime_error("Restart macOS to load the virtual audio driver");
                }
                if (!std::filesystem::exists(assets_directory() / "directions.bin")) {
                    throw std::runtime_error("Local THX engine assets are required");
                }
                auto route = std::make_unique<nommo::PlaybackRoute>(layout, candidate, assets_directory());
                route_outputs(layout);
                _speaker = candidate;
                _route = std::move(route);
            }
        }
        if (_route) _status.title = [NSString stringWithFormat:@"%s • Generic THX profile", layout.label];
    } catch (const std::exception& error) {
        _status.title = @(error.what());
    }
    _toggle.title = enabled ? @"Disable spatial audio" : @"Enable spatial audio";
    _toggle.state = enabled ? NSControlStateValueOn : NSControlStateValueOff;
}

@end

int main(int argc, char** argv) {
    @autoreleasepool {
        if (argc == 2 && std::string_view(argv[1]) == "--unregister-login-item") {
            auto* service = SMAppService.mainAppService;
            if (service.status != SMAppServiceStatusNotRegistered && service.status != SMAppServiceStatusNotFound) {
                NSError* error = nil;
                if (![service unregisterAndReturnError:&error]) {
                    std::fprintf(stderr, "%s\n", error.localizedDescription.UTF8String ?: "Could not remove the login item");
                    return 1;
                }
            }
            return 0;
        }
        auto* app = NSApplication.sharedApplication;
        [app setActivationPolicy:NSApplicationActivationPolicyAccessory];
        NommoSettings* delegate = [[NommoSettings alloc] init];
        app.delegate = delegate;
        [app run];
        (void)delegate;
    }
    return 0;
}
