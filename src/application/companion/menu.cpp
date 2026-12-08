#include "openosc/companion/link.hpp"
#include "openosc/i18n/utf8.hpp"
#include "openosc/i18n/text.hpp"
#include "openosc/companion/wifi_power.hpp"
#if defined(__arm__)
#include "openosc/application/bode_csv_file.hpp"
#include "openosc/application/controller.hpp"
#include "openosc/companion/quick_wifi.hpp"
#include "openosc/companion/upload_wake.hpp"
#include "openosc/storage/numbered_files.hpp"
#include "openosc/ui/components/qr_code.hpp"
#include "openosc/ui/editors/keyboard.hpp"
#include "openosc/ui/components/wifi_keys.hpp"
#include "openosc/application/decode_csv_file.hpp"
#include "openosc/companion/file_storage.hpp"
#include "openosc/platform/board.hpp"
#include "openosc/usb/instrument_usb.hpp"
#include <algorithm>
#include <cstdio>
#include <cstring>
#include <iterator>
#include <new>

namespace openosc {
namespace {
using companion::Command;
using companion::Flag;
using companion::Link;
using companion::Mode;
using ui::PropertyKind;

constexpr Mode WifiModes[] = {Mode::Off, Mode::AccessPoint, Mode::Station};

void signalValue(int8_t dbm, char *out, size_t size) {
    const auto quality = companion::signalQuality(dbm);
    if (quality == companion::SignalQuality::Unavailable) {
        i18n::copy(out, size, TextId::NotAvailable);
        return;
    }
    using T = TextId;
    static constexpr T names[] = {T::Count, T::CompanionSignalGood, T::CompanionSignalFair, T::CompanionSignalWeak};
    i18n::format<T::CompanionSignalValue>(out, size, i18n::Integer(dbm), tr(names[unsigned(quality)]));
}

void ipv4(uint32_t ip, char *out, size_t size) {
    std::snprintf(out, size, "%u.%u.%u.%u", unsigned(ip >> 24), unsigned(ip >> 16 & 255), unsigned(ip >> 8 & 255), unsigned(ip & 255));
}

class CompanionRows final : public ui::PropertyList {
public:
    // Password is the on-screen keyboard and Phone the QR page (fork): neither is a list of rows.
    enum class Page { Main, Scan, Password, Phone };
    enum Row { Power, Phone, WirelessSwd, Wifi, TxPower, WifiSignal, Networks, Tcp, Ble, BleSignal, Idle, AwakeCharging, Upload, Sync, Zone, Utc,
               Local, Network, Address, ApPassword, Pin, Development, MainCount };

    const char *title() const override {
        return page == Page::Main ? tr(TextId::MsgWirelessModule) : tr(TextId::MsgWiFiNetworks);
    }
    const char *notice() const override {
        if (page == Page::Scan) return link().scanning() ? tr(TextId::MsgScanning) : tr(TextId::MsgSelectANetwork);
        if (link().notice()) return link().notice();
        return link().state() == Link::State::On ? nullptr : tr(TextId::MsgDisconnectSwdDebuggerBeforeEnabling);
    }
    unsigned count() const override {
        if (page == Page::Main) return unsigned(MainCount) - (showDevelopment_ ? 0U : 2U);
        return page == Page::Scan ? 1 + link().networkCount() : 0;
    }
    Row mainRow(unsigned index) const {
        return Row(index + unsigned(!showDevelopment_ && index >= WirelessSwd));
    }
    unsigned mainIndex(Row row) const {
        return unsigned(row) - unsigned(!showDevelopment_ && row > WirelessSwd);
    }
    PropertyKind kind(unsigned row) const override {
        if (page == Page::Scan) return PropertyKind::Action;
        const auto item = mainRow(row);
        if (item == Power) return PropertyKind::Action;
        if (link().state() != Link::State::On && item != Utc && item != Zone && item != Local) return PropertyKind::Info;
        if (item == Phone) return PropertyKind::Action;
        switch (item) {
        case Wifi: case Idle: case Zone: return PropertyKind::Choice;
        case TxPower: return link().status().wifiPower ? PropertyKind::Choice : PropertyKind::Info;
        case Development: return link().status().developmentAvailable ? PropertyKind::Toggle : PropertyKind::Info;
        case Tcp: case Ble: return PropertyKind::Toggle;
        case AwakeCharging: return storesAwakeCharging() ? PropertyKind::Toggle : PropertyKind::Info;
        case WirelessSwd: case Networks: case Sync: return PropertyKind::Action;
        default: return PropertyKind::Info;
        }
    }
    TextId nameId(unsigned row) const override {
        using T = TextId;
        static constexpr T names[] = {T::CompanionPower, T::ForkConnectPhone, T::CompanionWirelessSwd, T::CompanionWifiMode, T::CompanionTxPower,
            T::CompanionWifiSignal, T::CompanionFindNetworks, T::CompanionWifiScpi, T::CompanionBluetooth,
            T::CompanionBleSignal, T::CompanionSleepIdle, T::CompanionAwakeCharging, T::CompanionUpload, T::CompanionSyncTime, T::CompanionTimeZone,
            T::CompanionUtc, T::CompanionLocalTime, T::CompanionNetwork, T::CompanionAddress, T::CompanionApPassword, T::CompanionBlePin, T::CompanionDevelopment};
        if (page == Page::Main) {
            if (row >= count()) return T::Count;
            const auto item = mainRow(row);
            return item == WifiSignal && link().status().mode == Mode::AccessPoint ? T::CompanionApSignal : names[item];
        }
        return page == Page::Scan && !row ? T::MsgScanAgain : T::Count; // A network's own name: name().
    }
    void name(unsigned row, char *out, size_t size) const override {
        const auto *n = page == Page::Scan && row ? link().network(row - 1) : nullptr;
        if (n) utf8::copy(out, size, n->ssid);
        else PropertyList::name(row, out, size);
    }
    void value(unsigned row, char *out, size_t size) const override {
        if (size) out[0] = '\0';
        if (page == Page::Scan) {
            if (const auto *n = row ? link().network(row - 1) : nullptr)
                i18n::format<TextId::CompanionNetworkSignal>(out, size, tr(n->secure ? TextId::CompanionSecured : TextId::CompanionOpen),
                                                             i18n::Integer(n->signal));
            return;
        }
        const auto &status = link().status();
        const auto item = mainRow(row);
        if (item == Power) {
            static constexpr TextId states[] = {TextId::Off, TextId::CompanionStarting, TextId::On, TextId::CompanionStopping,
                                                TextId::CompanionNoReply, TextId::CompanionSwd};
            i18n::copy(out, size, link().waitingForCapture() ? TextId::CompanionWaitingCapture : states[unsigned(link().state()) % 6]);
        } else if (item == Zone) {
            companion::TimeZone::format(link().zone(), out, size);
        } else if (item == Utc || item == Local) {
            const uint32_t seconds = item == Utc ? link().time(now) : link().localTime(now);
            if (seconds) std::snprintf(out, size, "%02lu:%02lu:%02lu", (unsigned long)(seconds / 3600 % 24),
                                      (unsigned long)(seconds / 60 % 60), (unsigned long)(seconds % 60));
            else i18n::copy(out, size, TextId::CompanionUnsynced);
        } else if (item == WifiSignal || item == BleSignal) {
            const auto signals = link().signals();
            signalValue(item == WifiSignal ? signals.wifi : signals.ble, out, size);
        } else if (item == Upload) { // Also while the module is off: its files wait (fork #47).
            const auto state = link().state();
            i18n::copy(out, size, companion::uploadRow(state == Link::State::Off, state == Link::State::On && status.reported, status.upload));
        } else if (link().state() == Link::State::On || link().state() == Link::State::Debug) {
            switch (item) {
            case Network: std::snprintf(out, size, "%s", status.ssid); break;
            case Address:
                if (status.ip) ipv4(status.ip, out, size);
                else i18n::copy(out, size, status.flags & Flag::Joining ? TextId::CompanionConnecting : TextId::CompanionOffline);
                break;
            case ApPassword: std::snprintf(out, size, "%s", status.apPassword); break;
            case TxPower:
                if (!(status.flags & Flag::WifiSettings)) i18n::copy(out, size, TextId::CompanionUpdateEsp);
                else PropertyList::value(row, out, size);
                break;
            case Development:
                if (!status.developmentAvailable) i18n::copy(out, size, TextId::CompanionUpdateEsp);
                else PropertyList::value(row, out, size);
                break;
            case AwakeCharging:
                if (!storesAwakeCharging()) i18n::copy(out, size, TextId::CompanionUpdateEsp);
                else PropertyList::value(row, out, size);
                break;
            case Pin:
                if (status.flags & Flag::Ble) std::snprintf(out, size, "%06lu", (unsigned long)status.pin);
                break;
            default: PropertyList::value(row, out, size); break;
            }
        }
    }
    unsigned options(unsigned row) const override {
        if (page != Page::Main) return 0;
        const auto item = mainRow(row);
        if (item == Zone) return companion::TimeZone::Count; // A setting of the instrument: also with the module off.
        if (link().state() != Link::State::On) return 0;
        if (item == TxPower) return link().status().wifiPower ? companion::WifiPowerCount : 0;
        if (item == Development) return link().status().developmentAvailable ? 2 : 0;
        return item == Wifi ? std::size(WifiModes) : item == Idle ? std::size(companion::IdleMinutes)
            : item == Tcp || item == Ble || (item == AwakeCharging && storesAwakeCharging()) ? 2 : 0;
    }
    unsigned option(unsigned row) const override {
        const auto &status = link().status();
        const auto item = mainRow(row);
        if (item == Zone) { const unsigned zone = companion::TimeZone::index(link().zone()); return zone < companion::TimeZone::Count ? zone : companion::TimeZone::Utc; }
        if (item == Wifi) return unsigned(std::find(std::begin(WifiModes), std::end(WifiModes), status.mode) - std::begin(WifiModes));
        if (item == TxPower) return companion::wifiPowerIndex(status.wifiPower);
        if (item == Ble) return bool(status.flags & Flag::Ble);
        if (item == Tcp) return bool(status.flags & Flag::Tcp);
        if (item == Development) return status.developmentEnabled;
        if (item == AwakeCharging) return bool(idle() & companion::IdleAwakeCharging);
        if (item == Idle) for (unsigned i = 0; i < options(row); ++i) if (companion::IdleMinutes[i] == companion::idleMinutes(idle())) return i;
        return 0;
    }
    void optionName(unsigned row, unsigned index, char *out, size_t size) const override {
        const auto item = mainRow(row);
        if (item == Zone) {
            if (index < companion::TimeZone::Count) companion::TimeZone::format(companion::TimeZone::Offsets[index], out, size);
            else if (size) out[0] = '\0';
        } else if (item == Wifi) {
            i18n::copy(out, size, index < std::size(WifiModes) ? ui::wifiModeName(WifiModes[index]) : TextId::Count);
        } else if (item == TxPower && index < companion::WifiPowerCount) {
            std::snprintf(out, size, "%s dBm", companion::WifiPowerLevels[index].dbm);
        } else if (item == Idle && index < options(row)) {
            if (!index) i18n::copy(out, size, TextId::CompanionNever);
            else std::snprintf(out, size, "%u min", unsigned(companion::IdleMinutes[index]));
        } else i18n::copy(out, size, index ? TextId::On : TextId::Off);
    }
    bool choose(unsigned row, unsigned index) override {
        if (index >= options(row)) return false;
        switch (mainRow(row)) {
        case Zone: link().zone(companion::TimeZone::Offsets[index]); return true; // Saved by companionKeys().
        case Wifi: return link().set(Command::Mode, uint8_t(WifiModes[index]));
        case Idle: return setIdle(companion::idleWith(idle(), companion::IdleMinutes[index], UINT8_MAX));
        case AwakeCharging: return setIdle(companion::idleWith(idle(), UINT8_MAX, index));
        case TxPower: return link().set(Command::WifiPower, companion::WifiPowerLevels[index].quarters);
        case Tcp: return link().set(Command::Tcp, index);
        case Ble: return link().set(Command::Bluetooth, index);
        case Development: return showDevelopment_ && link().set(Command::DevelopmentMode, index);
        default: return false;
        }
    }
    // The idle byte (minutes and "Stay awake while charging" share it): the one sent last until a Status
    // brings it back, so a change of the other row soon after does not build on the older value.
    uint8_t idle() const {
        const auto shown = link().status().idle;
        return idleSentAt_ && shown != idleSent_ && uint32_t(now - idleSentAt_) < IdleConfirmMs ? idleSent_ : shown;
    }
    bool setIdle(uint8_t value) {
        if (!link().set(Command::Idle, value)) return false;
        idleSent_ = value;
        idleSentAt_ = now | 1; // Never 0: 0 means nothing sent.
        return true;
    }
    // A module that reports its upload state (fork #29) stores IdleAwakeCharging; an older one refuses it.
    static bool storesAwakeCharging() { return link().status().upload != companion::UploadState::Unknown; }
    void clearPassword() { keyboard.clear(); }
    ui::Keyboard keyboard; // The Wi-Fi password as typed (Page::Password).
    static Link &link() { return companion::link(); }
    uint32_t now = 0;
    Page page = Page::Main;
    unsigned chosenNetwork = 0;
    char chosenSsid[companion::SsidBytes + 1]{}; // A new scan may put another network at chosenNetwork.
    unsigned rendered = 0;

private:
    static constexpr uint32_t IdleConfirmMs = 2000; // Statuses every ~0.55 s: a few chances to bring it back.
    uint8_t idleSent_ = 0;
    uint32_t idleSentAt_ = 0;
    const bool showDevelopment_ = companion::Uart::debugAllowed();
};
CompanionRows &rows() {
    alignas(CompanionRows) static uint8_t storage[sizeof(CompanionRows)];
    static auto *menu = new (storage) CompanionRows;
    return *menu;
}
companion::UploadWake uploadWake; // Woken to send files (fork #29).
}

void ApplicationController::openCompanion() {
    auto &menu = rows();
    menu.page = CompanionRows::Page::Main;
    menu.clearPassword();
    menu.now = Board::milliseconds();
    menu.rendered = companion::link().revision();
    uploadWake.user(); // In front of the user now: no longer put back to sleep after sending.
    state_.settingsOpen = false;
    openPanel(Panel::Companion, menu);
}
void ApplicationController::companionKeys(uint32_t keys, uint32_t now) {
    using Menu = CompanionRows;
    using Page = Menu::Page;
    using Outcome = ui::PropertyNavigator::Outcome;
    if (!keys) return;
    auto &link = companion::link();
    link.activity();
    uploadWake.user();
    auto &menu = rows();
    if (menu.page == Page::Password) { // The keyboard: arrows move, MENU types, F1 layer, F2 delete, F3 connect, F4 back.
        auto &keyboard = menu.keyboard;
        if (keys & Keypad::F4) {
            menu.clearPassword();
            menu.page = Page::Scan;
            navigator_.reset(menu.chosenNetwork + 1);
        } else if (keys & Keypad::F3) {
            const auto *network = link.network(menu.chosenNetwork);
            if (!network || std::strcmp(network->ssid, menu.chosenSsid)) { // The list changed: choose again.
                menu.clearPassword();
                menu.page = Page::Scan;
                navigator_.reset();
                view_.notify(Tooltip::Unavailable, tr(TextId::MsgSelectANetwork), now);
            } else if (keyboard.length() < companion::MinPasswordBytes)
                view_.notify(Tooltip::Unavailable, tr(TextId::MsgUseAtLeast8Characters), now);
            else if (link.join(menu.chosenNetwork, keyboard.text())) {
                menu.clearPassword();
                menu.page = Page::Main;
                navigator_.reset(menu.mainIndex(Menu::Networks));
            } else view_.notify(Tooltip::Unavailable, tr(TextId::MsgCompanionCommandUnavailable), now);
        } else if (keys & Keypad::F2) keyboard.erase();
        else if (keys & Keypad::F1) keyboard.nextLayer();
        else if (keys & Keypad::Menu) keyboard.add();
        else if (keys & Keypad::Left) keyboard.move(-1, 0);
        else if (keys & Keypad::Right) keyboard.move(1, 0);
        else if (keys & Keypad::Up) keyboard.move(0, -1);
        else if (keys & Keypad::Down) keyboard.move(0, 1);
        else return;
        showCompanion();
        return;
    }
    if (menu.page == Page::Phone) { // Any of the menu's own keys leaves it.
        if (!(keys & (Keypad::F4 | Keypad::Left | Keypad::Menu))) return;
        menu.page = Page::Main;
        navigator_.reset(menu.mainIndex(Menu::Phone));
        showCompanion();
        return;
    }
    const auto result = navigator_.keys(keys, menu);
    // Time zone: kept with the settings. Its own row only: a change of another row never writes a zone.
    if (result == Outcome::Changed && menu.page == Page::Main && menu.mainRow(navigator_.row()) == Menu::Zone &&
        prefs_.utcOffsetQuarters != link.zone()) {
        prefs_.utcOffsetQuarters = link.zone();
        changed(now);
    }
    if (result == Outcome::Back) {
        menu.clearPassword();
        if (menu.page == Page::Main) {
            panel_ = Panel::None;
            state_.settingsOpen = true;
            navigator_.reset(settingsMenu_.selected());
            showSettings();
            return;
        }
        menu.page = Page::Main; // From the networks: the keyboard and Connect phone take their own keys.
        navigator_.reset(menu.mainIndex(Menu::Networks));
    } else if (result == Outcome::Activate) {
        const unsigned row = navigator_.row();
        bool accepted = true;
        if (menu.page == Page::Main) {
            const auto item = menu.mainRow(row);
            if (item == Menu::Power) companionPower(now); // Refused: its own notice.
            if (item == Menu::Phone) menu.page = Page::Phone;
            if (item == Menu::WirelessSwd) accepted = link.request(Command::PrepareSwd);
            if (item == Menu::Networks) {
                accepted = link.request(Command::Scan);
                if (accepted) { menu.page = Page::Scan; navigator_.reset(); }
            }
            if (item == Menu::Sync) accepted = link.request(Command::Clock);
        } else if (menu.page == Page::Scan) {
            if (!row) accepted = link.request(Command::Scan);
            else if (const auto *network = link.network(row - 1)) {
                menu.chosenNetwork = row - 1;
                std::snprintf(menu.chosenSsid, sizeof menu.chosenSsid, "%s", network->ssid);
                if (network->secure) {
                    menu.clearPassword(); menu.page = Page::Password; navigator_.reset();
                } else {
                    accepted = link.join(menu.chosenNetwork, "");
                    if (accepted) { menu.page = Page::Main; navigator_.reset(menu.mainIndex(Menu::Networks)); }
                }
            }
        }
        if (!accepted) view_.notify(Tooltip::Unavailable, tr(TextId::MsgCompanionCommandUnavailable), now);
    } else if (result == Outcome::Refused) view_.notify(Tooltip::Unavailable, tr(TextId::MsgCompanionCommandUnavailable), now);
    showCompanion();
}
void ApplicationController::companionSoftKeys(ui::SoftKeys &keys) const {
    if (!companionTyping()) return;
    const auto &keyboard = rows().keyboard;
    keys.keys[0] = {keyboard.nextLayerName(), "", true};
    keys.keys[1] = {TextId::CompanionDeleteLast, "", keyboard.length() != 0};
    keys.keys[2] = {TextId::CompanionConnect, "", true};
}
bool ApplicationController::companionTyping() const {
    return panel_ == Panel::Companion && rows().page == CompanionRows::Page::Password;
}
void ApplicationController::showCompanion() {
    using Page = CompanionRows::Page;
    auto &menu = rows();
    auto &link = companion::link();
    const auto &status = link.status();
    const bool on = link.state() == Link::State::On;
    if (menu.page == Page::Password) {
        view_.passwordKeyboard(menu.keyboard, menu.chosenSsid);
        return;
    }
    if (menu.page == Page::Phone) {
        // Access point: the code joins the module's own network. Station with an address: it opens the
        // web admin on a phone in the same network.
        char code[ui::QrCode::wifiBytes(companion::SsidBytes, companion::PasswordBytes)] = "", address[24] = "";
        if (on && status.ip) ipv4(status.ip, address, sizeof address);
        const bool accessPoint = on && status.mode == Mode::AccessPoint;
        if (accessPoint) ui::QrCode::wifi(code, sizeof code, status.ssid, status.apPassword);
        else if (on && status.mode == Mode::Station && status.ip) std::snprintf(code, sizeof code, "http://%s/", address);
        view_.connectPhone(code, on ? status.ssid : "", accessPoint ? status.apPassword : nullptr, address);
        return;
    }
    view_.properties(menu, navigator_);
}
bool ApplicationController::companionPower(uint32_t now) {
    auto &link = companion::link();
    if (link.active() && link.status().developmentEnabled) {
        view_.notify(Tooltip::Unavailable, tr(TextId::MsgDevelopmentModeKeepsPowerOn), now);
        return false;
    }
    if (!link.active() && battery_.state().companionLow) {
        view_.notify(Tooltip::Unavailable, tr(TextId::MsgBatteryTooLowForTheCompanion), now);
        return false;
    }
    const bool on = !link.active();
    if (on ? link.start() : link.stop()) {
        // As the user left it (bve#443): off at once; on once the module answers (serviceCompanion).
        if (!on && prefs_.companionPower()) { prefs_.setCompanionPower(false); changed(now); }
        return true;
    }
    view_.notify(Tooltip::Unavailable, tr(TextId::MsgCompanionCommandUnavailable), now);
    return false;
}
void ApplicationController::quickWifiKeys(ui::SoftKeys &keys) {
    using State = Link::State;
    const auto &link = companion::link();
    const auto state = link.state();
    ui::wifiKeys(keys, state == State::On ? ui::WifiPower::On : state == State::Starting || state == State::Stopping ? ui::WifiPower::Busy
                                                                                                                   : ui::WifiPower::Off,
                 link.status().mode);
    quickWifi_ = true;
    quickWifiRevision_ = link.revision();
}
// F1 the companion's power, F2 the next Wi-Fi mode while it is awake: true when the key was theirs.
bool ApplicationController::quickWifi(uint32_t keys, uint32_t now) {
    if (!(keys & (Keypad::F1 | Keypad::F2))) return false;
    refreshSoftKeys(); // The keys of the panel in front now, even one a command opened or closed.
    if (!quickWifi_) return false;
    auto &link = companion::link();
    const auto state = link.state();
    link.activity();
    uploadWake.user();
    if (keys & Keypad::F1) {
        if (state != Link::State::Starting && state != Link::State::Stopping) companionPower(now); // "...": inert.
    } else if (state == Link::State::On) {
        const auto mode = companion::nextMode(link.status().mode, link.noNetwork());
        if (mode == link.status().mode) view_.notify(Tooltip::Unavailable, tr(TextId::MsgCompanionChooseFind), now); // AP, no network.
        else if (!link.set(Command::Mode, uint8_t(mode))) view_.notify(Tooltip::Unavailable, tr(TextId::MsgCompanionCommandUnavailable), now);
    }
    refreshSoftKeys();
    return true;
}
void ApplicationController::serviceCompanion(uint32_t now, scpi::Engine &engine) {
    auto &link = companion::link();
    // A cell too low for the companion puts it to sleep; it stays asleep until woken (fork #22). Only once On:
    // its Hello has brought the status, so Development Mode is known and keeps it on, as against the power key.
    // Wireless SWD (State::Debug) is left alone too.
    if (battery_.state().companionLow && link.state() == companion::Link::State::On &&
        !link.status().developmentEnabled && link.stop())
        view_.notify(Tooltip::Critical, tr(TextId::MsgBatteryTooLowForTheCompanion), now);
    // "Stay awake while charging" (fork #14): on external power every Status counts as use, so the
    // module's idle timer starts from zero when the charger goes.
    if (link.state() == companion::Link::State::On && companion::awakeWhileCharging(battery_.state().external, link.status().idle))
        link.activity();
    if (uiReady_ && shutdown_ == Shutdown::None && !recoveryPending_) {
        using Phase = companion::UploadWake::Phase;
        using State = companion::Link::State;
        const auto state = link.state();
        const auto phase = state == State::Off || state == State::Unavailable ? Phase::Asleep
                         : state == State::Starting ? Phase::Waking : state == State::On ? Phase::Awake : Phase::Other;
        const auto &status = link.status();
        const auto action = uploadWake.poll({now, phase, status.upload, storage::publishedCount(),
                                             status.mode == Mode::Station && status.ip != 0, battery_.state().companionLow,
                                             // Its time as a Status reports it: by then the link's speed is agreed,
                                             // and the request leaves the one slot it shares with the user's at once.
                                             !link.time(now), status.reported && (status.flags & Flag::TimeValid),
                                             status.scpiSession || status.signals.apClients != 0,
                                             bool(status.flags & Flag::FileRequest), prefs_.companionPower(),
                                             !battery_.companionSettled(), prefs_.companionUpload()});
        // The next start wakes a module left on (bve#443, fork #52).
        if (uploadWake.leftOn() && !prefs_.companionPower()) { prefs_.setCompanionPower(true); changed(now); }
        // Whether it sends files, for a file written while it is off (fork #47).
        if (const bool sends = uploadWake.sends(prefs_.companionUpload()); sends != prefs_.companionUpload()) {
            prefs_.setCompanionUpload(sends);
            changed(now);
        }
        if (action == companion::UploadWake::Action::Wake) link.start(uploadWake.quiet()); // Left on: as the Power row.
        else if (action == companion::UploadWake::Action::Sleep) link.stop();
        else if (action == companion::UploadWake::Action::Clock && link.request(Command::Clock)) uploadWake.clockSent(now);
        else if (action == companion::UploadWake::Action::Hint)
            view_.notify(Tooltip::Advisory, tr(TextId::MsgCompanionOffFilesWait), now);
    }
    if (panel_ != Panel::Companion && !link.needsService(now)) return;
    const bool storageReady = uiReady_ && fs_.mounted() && shutdown_ == Shutdown::None && !recoveryPending_;
    // No writer of a .TMP runs while the web may delete or download one (fork #19).
    companion::serviceFileStorage(now, storageReady, storageReady && !shots_.busy() &&
        !decodeCsvFile().busy() && !bodeCsvFile().busy() &&
        !data_.scopeRecording() && !data_.meterLogger().active() && !data_.meterSession().active() &&
        !imageReader_.busy() && panel_ != Panel::Images && !capturesBrowsing() && !sessionsBrowsing() && !awgFiles_ &&
        !upload_.open()); // An SCPI firmware upload owns its .TMP and the name it replaces in /openosc/UPDATE.
    if (shutdown_ != Shutdown::None || recoveryPending_) link.stop(true);
    now = Board::milliseconds(); // Storage work can precede the first wire poll of a reserved window.
    auto &menu = rows();
    const auto previous = link.time(menu.now);
    link.poll(now, link.engaged() && data_.companionWindow(link.state() == companion::Link::State::Stopping,
                                                         link.captureWaitStarved(now)), *usb_, engine);
    const auto utc = link.time(now);
    const bool nextSecond = utc ? utc != previous :
        link.state() == companion::Link::State::On && now / 1000 != menu.now / 1000;
    menu.now = now;
    if (panel_ != Panel::Companion && menu.keyboard.length()) menu.clearPassword();
    if (panel_ == Panel::Companion && (menu.rendered != link.revision() ||
        (nextSecond && menu.page == CompanionRows::Page::Main && navigator_.mode() == ui::PropertyNavigator::Mode::Browse))) {
        if (navigator_.row() >= menu.count()) navigator_.reset();
        menu.rendered = link.revision();
        showCompanion();
    }
    if (quickWifi_ && quickWifiRevision_ != link.revision()) refreshSoftKeys(); // Awake, asleep, a new mode.
}
}
#endif
