// Adapted from TeamGDB/Yakumo (MIT License; see native/psprecomp/NOTICE.md).
//
// sceUtility dialogs (OSK, MsgDialog, Netconf), USA ULUS-10509 Peace Walker
// system parameters, and clean-room MIT offline sceWlanDrv / sceNet stubs.
#include "psp_runtime/hle/hle_common.hpp"
#include "psp_runtime/hle/utility_dialog.hpp"

#include "psprecomp/common.hpp"

#include <algorithm>
#include <array>
#include <cstdlib>
#include <iostream>
#include <optional>
#include <string>
#include <vector>

namespace pw::hle {
namespace {

// PSP system parameter IDs for sceUtilityGetSystemParamInt / String.
namespace sysparam {
constexpr std::uint32_t kNickname = 1u;
constexpr std::uint32_t kAdhocChannel = 2u;
constexpr std::uint32_t kWlanPowerSave = 3u;
constexpr std::uint32_t kDateFormat = 4u;
constexpr std::uint32_t kTimeFormat = 5u;
constexpr std::uint32_t kTimezone = 6u;
constexpr std::uint32_t kDaylightSavings = 7u;
constexpr std::uint32_t kLanguage = 8u;
constexpr std::uint32_t kConfirmButton = 9u;
} // namespace sysparam

// SceUtilityOskParams offsets (after common dialog header).
namespace osk {
constexpr std::uint32_t kFieldCount = 0x30u;
constexpr std::uint32_t kFields = 0x34u;
constexpr std::uint32_t kState = 0x38u;

constexpr std::uint32_t kDescription = 0x1Cu;
constexpr std::uint32_t kInitialText = 0x20u;
constexpr std::uint32_t kOutputLength = 0x24u; // UTF-16 units including terminator
constexpr std::uint32_t kOutputText = 0x28u;
constexpr std::uint32_t kResult = 0x2Cu;
constexpr std::uint32_t kOutputLimit = 0x30u; // max characters; 0 = buffer decides

constexpr std::uint32_t kResultCancelled = 1u;
constexpr std::uint32_t kResultChanged = 2u;
constexpr std::uint32_t kDialogCancelled = 1u;
} // namespace osk

// SceUtilityMsgDialogParams offsets (after common dialog header).
namespace msg {
constexpr std::uint32_t kMode = 0x34u; // 0: error code, 1: text
constexpr std::uint32_t kErrorValue = 0x38u;
constexpr std::uint32_t kMessage = 0x3Cu; // char[512], UTF-8
constexpr std::uint32_t kOptions = 0x23Cu;
constexpr std::uint32_t kButtonPressed = 0x240u;
constexpr std::uint32_t kMinimumSize = 0x244u;

constexpr std::uint32_t kModeError = 0u;
constexpr std::uint32_t kOptionYesNo = 0x10u;
constexpr std::uint32_t kPressedYes = 1u;
} // namespace msg

struct OskAnswer {
    bool cancelled{};
    std::string text;
};

struct OskState {
    std::uint32_t params{};
    std::uint32_t status{dialog_status::kNone};
    std::optional<OskAnswer> answer;
};

UtilityConfig &config_storage() {
    static UtilityConfig config;
    return config;
}

OskState &osk_state() {
    static OskState state;
    return state;
}

DialogLifecycle &msg_dialog() {
    static DialogLifecycle dialog;
    return dialog;
}

DialogLifecycle &netconf_dialog() {
    static DialogLifecycle dialog;
    return dialog;
}

bool trace_osk() {
    static const bool enabled = std::getenv("PW_TRACE_OSK") != nullptr;
    return enabled;
}

std::string read_utf16(const GuestMemory &memory, std::uint32_t address, std::size_t max_units = 512u) {
    std::string text;
    if (address == 0u) return text;
    for (std::size_t i = 0; i < max_units; ++i) {
        char32_t c = memory.load16(address + static_cast<std::uint32_t>(i) * 2u);
        if (c == 0u) break;
        if (c >= 0xD800u && c < 0xDC00u && i + 1u < max_units) {
            const char32_t low = memory.load16(address + static_cast<std::uint32_t>(i + 1u) * 2u);
            if (low >= 0xDC00u && low < 0xE000u) {
                c = 0x10000u + ((c - 0xD800u) << 10u) + (low - 0xDC00u);
                ++i;
            }
        }
        if (c < 0x80u) {
            text.push_back(static_cast<char>(c));
        } else if (c < 0x800u) {
            text.push_back(static_cast<char>(0xC0u | (c >> 6u)));
            text.push_back(static_cast<char>(0x80u | (c & 0x3Fu)));
        } else if (c < 0x10000u) {
            text.push_back(static_cast<char>(0xE0u | (c >> 12u)));
            text.push_back(static_cast<char>(0x80u | ((c >> 6u) & 0x3Fu)));
            text.push_back(static_cast<char>(0x80u | (c & 0x3Fu)));
        } else {
            text.push_back(static_cast<char>(0xF0u | (c >> 18u)));
            text.push_back(static_cast<char>(0x80u | ((c >> 12u) & 0x3Fu)));
            text.push_back(static_cast<char>(0x80u | ((c >> 6u) & 0x3Fu)));
            text.push_back(static_cast<char>(0x80u | (c & 0x3Fu)));
        }
    }
    return text;
}

void write_utf16(GuestMemory &memory, std::uint32_t address, const std::string &text, std::uint32_t capacity) {
    if (address == 0u || capacity == 0u) return;
    std::vector<std::uint16_t> units;
    for (std::size_t i = 0; i < text.size();) {
        const auto byte = static_cast<unsigned char>(text[i]);
        int extra = byte >= 0xF0u ? 3 : byte >= 0xE0u ? 2 : byte >= 0xC0u ? 1 : 0;
        char32_t c = extra == 3 ? (byte & 0x07u) : extra == 2 ? (byte & 0x0Fu) : extra == 1 ? (byte & 0x1Fu) : byte;
        ++i;
        for (; extra > 0 && i < text.size(); --extra, ++i)
            c = (c << 6u) | (static_cast<unsigned char>(text[i]) & 0x3Fu);
        const std::size_t needed = c >= 0x10000u ? 2u : 1u;
        if (units.size() + needed > capacity - 1u) break;
        if (c >= 0x10000u) {
            units.push_back(static_cast<std::uint16_t>(0xD800u + ((c - 0x10000u) >> 10u)));
            units.push_back(static_cast<std::uint16_t>(0xDC00u + ((c - 0x10000u) & 0x3FFu)));
        } else {
            units.push_back(static_cast<std::uint16_t>(c));
        }
    }
    units.push_back(0u);
    for (std::size_t i = 0; i < units.size(); ++i)
        memory.store16(address + static_cast<std::uint32_t>(i) * 2u, units[i]);
}

std::uint32_t field_address(const GuestMemory &memory, std::uint32_t params) {
    if (params == 0u || memory.load32(params + osk::kFieldCount) == 0u) return 0u;
    return memory.load32(params + osk::kFields);
}

std::size_t field_max_length(const GuestMemory &memory, std::uint32_t field) {
    const std::uint32_t capacity = memory.load32(field + osk::kOutputLength);
    const std::uint32_t limit = memory.load32(field + osk::kOutputLimit);
    const std::uint32_t room = capacity > 0u ? capacity - 1u : 0u;
    return limit != 0u ? std::min(limit, room) : room;
}

void set_osk_status(GuestMemory &memory, std::uint32_t status) {
    osk_state().status = status;
    if (osk_state().params != 0u) memory.store32(osk_state().params + osk::kState, status);
}

void deliver_osk(GuestMemory &memory) {
    OskState &state = osk_state();
    const OskAnswer answer = std::move(*state.answer);
    state.answer.reset();
    const std::uint32_t field = field_address(memory, state.params);
    if (field != 0u) {
        if (!answer.cancelled) {
            const auto units = static_cast<std::uint32_t>(field_max_length(memory, field) + 1u);
            write_utf16(memory, memory.load32(field + osk::kOutputText), answer.text, units);
        }
        memory.store32(field + osk::kResult, answer.cancelled ? osk::kResultCancelled : osk::kResultChanged);
    }
    memory.store32(state.params + dialog_common::kResultOffset, answer.cancelled ? osk::kDialogCancelled : 0u);
    set_osk_status(memory, dialog_status::kQuit);
}

std::uint32_t poll_osk(GuestMemory &memory) {
    OskState &state = osk_state();
    const std::uint32_t reported = state.status;
    switch (state.status) {
    case dialog_status::kInit:
        set_osk_status(memory, dialog_status::kVisible);
        break;
    case dialog_status::kVisible:
        if (state.answer) deliver_osk(memory);
        break;
    case dialog_status::kFinished:
        set_osk_status(memory, dialog_status::kNone);
        state.params = 0u;
        break;
    default:
        break;
    }
    return reported;
}

void answer_osk_request(const GuestMemory &memory, std::uint32_t field) {
    OskState &state = osk_state();
    const UtilityConfig &cfg = config_storage();
    const std::string initial = field != 0u ? read_utf16(memory, memory.load32(field + osk::kInitialText)) : "";
    const std::size_t max_length = field != 0u ? field_max_length(memory, field) : 0u;
    if (cfg.osk_launcher && field != 0u && max_length > 0u) {
        OskRequest request;
        request.prompt = read_utf16(memory, memory.load32(field + osk::kDescription));
        request.title = request.prompt.empty() ? "Enter text" : request.prompt;
        if (request.prompt == request.title) request.prompt.clear();
        request.initial = initial;
        request.max_length = max_length;
        const bool opened = cfg.osk_launcher(std::move(request), [](std::optional<std::string> text) {
            osk_state().answer = OskAnswer{!text.has_value(), text.value_or(std::string{})};
        });
        if (opened) return;
    }
    state.answer = OskAnswer{false, initial.empty() ? cfg.nickname : initial};
}

void register_system_params(HleRegistrar &hle) {
    const auto success = [](Runtime &, AllegrexContext &ctx) { finish_hle(ctx, 0u); };

    hle.add("sceUtility", "sceUtilityGetSystemParamInt", [](Runtime &rt, AllegrexContext &ctx) {
        const UtilityConfig &cfg = config_storage();
        std::uint32_t value = 0u;
        switch (arg(ctx, 0)) {
        case sysparam::kAdhocChannel:
            value = cfg.adhoc_channel;
            break;
        case sysparam::kWlanPowerSave:
            value = 0u;
            break;
        case sysparam::kDateFormat:
            value = cfg.date_format;
            break;
        case sysparam::kTimeFormat:
            value = cfg.time_format;
            break;
        case sysparam::kTimezone:
            value = 0u;
            break;
        case sysparam::kDaylightSavings:
            value = 0u;
            break;
        case sysparam::kLanguage:
            value = cfg.language;
            break;
        case sysparam::kConfirmButton:
            value = cfg.confirm_button;
            break;
        default:
            break;
        }
        if (arg(ctx, 1) != 0u) rt.memory().store32(arg(ctx, 1), value);
        finish_hle(ctx, 0u);
    });

    hle.try_add("sceUtility", "sceUtilityGetSystemParamString", [](Runtime &rt, AllegrexContext &ctx) {
        const std::uint32_t id = arg(ctx, 0);
        const std::uint32_t out = arg(ctx, 1);
        const std::uint32_t len = arg(ctx, 2);
        if (id == sysparam::kNickname) {
            write_cstring(rt.memory(), out, config_storage().nickname, len);
        } else {
            write_cstring(rt.memory(), out, "", len);
        }
        finish_hle(ctx, 0u);
    });

    hle.add("sceUtility", "sceUtilityLoadModule", success);
    hle.add("sceUtility", "sceUtilityUnloadModule", success);
}

void register_osk(HleRegistrar &hle) {
    hle.add("sceUtility", "sceUtilityOskInitStart", [](Runtime &rt, AllegrexContext &ctx) {
        auto &memory = rt.memory();
        OskState &state = osk_state();
        const std::uint32_t params = arg(ctx, 0);
        if (trace_osk()) std::cout << "[osk] InitStart " << psprecomp::hex32(params) << "\n";
        if (state.status != dialog_status::kNone) {
            finish_hle(ctx, kErrorUtilityInvalidStatus);
            return;
        }
        state.params = params;
        state.answer.reset();
        set_osk_status(memory, dialog_status::kInit);
        answer_osk_request(memory, field_address(memory, params));
        finish_hle(ctx, 0u);
    });

    hle.add("sceUtility", "sceUtilityOskUpdate", [](Runtime &rt, AllegrexContext &ctx) {
        if (osk_state().status == dialog_status::kVisible && osk_state().answer) deliver_osk(rt.memory());
        finish_hle(ctx, 0u);
    });

    hle.add("sceUtility", "sceUtilityOskGetStatus", [](Runtime &rt, AllegrexContext &ctx) {
        finish_hle(ctx, poll_osk(rt.memory()));
    });

    hle.add("sceUtility", "sceUtilityOskShutdownStart", [](Runtime &rt, AllegrexContext &ctx) {
        OskState &state = osk_state();
        if (state.status != dialog_status::kQuit) {
            finish_hle(ctx, kErrorUtilityInvalidStatus);
            return;
        }
        set_osk_status(rt.memory(), dialog_status::kFinished);
        finish_hle(ctx, 0u);
    });
}

void register_msg_dialog(HleRegistrar &hle) {
    hle.add("sceUtility", "sceUtilityMsgDialogInitStart", [](Runtime &rt, AllegrexContext &ctx) {
        auto &memory = rt.memory();
        const std::uint32_t params = arg(ctx, 0);
        const std::uint32_t size = memory.load32(params + dialog_common::kSizeOffset);
        const std::uint32_t mode = memory.load32(params + msg::kMode);
        const std::uint32_t options = size >= msg::kMinimumSize ? memory.load32(params + msg::kOptions) : 0u;
        if (mode == msg::kModeError) {
            std::cerr << "[msgdialog] error " << psprecomp::hex32(memory.load32(params + msg::kErrorValue)) << "\n";
        } else {
            std::cerr << "[msgdialog] \"" << read_cstring(memory, params + msg::kMessage, 512u) << "\""
                      << ((options & msg::kOptionYesNo) != 0u ? " [yes/no -> yes]" : " [ok]") << "\n";
        }
        if (size >= msg::kMinimumSize) memory.store32(params + msg::kButtonPressed, msg::kPressedYes);
        memory.store32(params + dialog_common::kResultOffset, 0u);
        msg_dialog().start();
        finish_hle(ctx, 0u);
    });

    hle.add("sceUtility", "sceUtilityMsgDialogUpdate", [](Runtime &, AllegrexContext &ctx) {
        (void)msg_dialog().poll();
        finish_hle(ctx, 0u);
    });

    hle.add("sceUtility", "sceUtilityMsgDialogGetStatus", [](Runtime &, AllegrexContext &ctx) {
        finish_hle(ctx, msg_dialog().poll());
    });

    hle.add("sceUtility", "sceUtilityMsgDialogShutdownStart", [](Runtime &, AllegrexContext &ctx) {
        if (!msg_dialog().active()) {
            finish_hle(ctx, kErrorUtilityInvalidStatus);
            return;
        }
        (void)msg_dialog().shutdown();
        finish_hle(ctx, 0u);
    });
}

void register_offline_wlan_and_net(HleRegistrar &hle) {
    // Clean-room MIT offline networking stubs: report WLAN switch OFF and
    // complete Netconf dialogs as cancelled so single-player ULUS-10509 never
    // blocks waiting for an Ad Hoc / Infrastructure socket.
    constexpr std::array<std::uint8_t, 6> kLocalMac = {0x02u, 0x50u, 0x57u, 0x10u, 0x50u, 0x09u};
    const auto write_mac = [kLocalMac](Runtime &rt, AllegrexContext &ctx) {
        const std::uint32_t out = arg(ctx, 0);
        if (out != 0u) {
            for (std::uint32_t i = 0; i < 6u; ++i) rt.memory().store8(out + i, kLocalMac[i]);
        }
        finish_hle(ctx, 0u);
    };
    const auto success = [](Runtime &, AllegrexContext &ctx) { finish_hle(ctx, 0u); };

    hle.add("sceWlanDrv", "sceWlanGetSwitchState", [](Runtime &, AllegrexContext &ctx) {
        finish_hle(ctx, 0u); // WLAN hardware switch OFF
    });
    hle.add("sceWlanDrv", "sceWlanGetEtherAddr", write_mac);

    hle.add("sceNet", "sceNetInit", success);
    hle.add("sceNet", "sceNetTerm", success);
    hle.add("sceNet", "sceNetFreeThreadinfo", success);
    hle.add("sceNet", "sceNetGetLocalEtherAddr", write_mac);

    hle.add("sceUtility", "sceUtilityNetconfInitStart", [](Runtime &rt, AllegrexContext &ctx) {
        const std::uint32_t params = arg(ctx, 0);
        if (params != 0u) rt.memory().store32(params + dialog_common::kResultOffset, 1u); // cancelled (offline)
        netconf_dialog().start();
        finish_hle(ctx, 0u);
    });
    hle.add("sceUtility", "sceUtilityNetconfUpdate", [](Runtime &, AllegrexContext &ctx) {
        (void)netconf_dialog().poll();
        finish_hle(ctx, 0u);
    });
    hle.add("sceUtility", "sceUtilityNetconfGetStatus", [](Runtime &, AllegrexContext &ctx) {
        finish_hle(ctx, netconf_dialog().poll());
    });
    hle.add("sceUtility", "sceUtilityNetconfShutdownStart", [](Runtime &, AllegrexContext &ctx) {
        if (!netconf_dialog().active()) {
            finish_hle(ctx, kErrorUtilityInvalidStatus);
            return;
        }
        (void)netconf_dialog().shutdown();
        finish_hle(ctx, 0u);
    });
}

} // namespace

void set_utility_config(UtilityConfig config) {
    config_storage() = std::move(config);
}

const UtilityConfig &utility_config() {
    return config_storage();
}

void register_utility(HleRegistrar &hle) {
    register_system_params(hle);
    register_osk(hle);
    register_msg_dialog(hle);
    register_offline_wlan_and_net(hle);
}

void reset_utility_state() {
    osk_state() = OskState{};
    msg_dialog().reset();
    netconf_dialog().reset();
    config_storage() = UtilityConfig{};
}

} // namespace pw::hle
