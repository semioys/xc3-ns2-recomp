// SPDX-License-Identifier: GPL-3.0-or-later
// Xenoblade Chronicles 3 - Switch 2 Edition: identity and file names (nxrt/game.h Info). Pure data, no runtime.
//
// Facts: title 010074F013262000 (program 040074F013262001), NS2 Edition (NUP v1, display version 3.0.0); ExeFS modules
// main/sdk/subsdk0..3/rtld, all NSO0. sdk, subsdk0..3 and rtld are byte-identical to Xenoblade DE's (NintendoSDK_NVN-3_5_0).
#include "xc3ns2_game.h"

namespace nxrt::games::xc3ns2 {

const game::Info& data_info() {
    static const game::Info info = [] {
        game::Info g;
        g.id = "xc3ns2";
        g.title = "Xenoblade Chronicles 3 (Switch 2 Edition)";
        g.product = "Xenoblade Chronicles 3 NS2 PC";
        g.short_title = "Xenoblade 3";
        g.program_id = 0x010074F013262000ull;
        g.version = "3.0.0";
        g.main_base = 0x7100000000ull;
        // control.nacp SupportedLanguage = 0x70DE: BritishEnglish, Japanese, French, German, Spanish, Italian,
        // Korean, TraditionalChinese, SimplifiedChinese (no American English entry of its own).
        g.languages = 0x70DEu;
        g.platform = game::Platform::Switch2;
        // The same sdk (so the same NVN2 driver) as Xenoblade DE, whose value of 30 is kept until the boot log says otherwise.
        g.nvn_api_minor = 30;
        g.present_interval_hz = 0;             // set once the boot log shows how the game handles vsync
        g.frame_gen_hudless_default = true;
        g.exe_name = "xc3ns2.exe";
        g.setup_exe_name = "xc3ns2_setup.exe";
        g.launcher_ini = "xc3ns2_launcher.ini";
        g.game_ini = "xc3ns2.ini";
        g.shader_pack = "shader_cache.xc3ns2shc";
        g.save_folder = "XenobladeXC3NS2RecompPC";
        g.jc2_mouse_default = "";              // auto
        return g;
    }();
    return info;
}

}  // namespace nxrt::games::xc3ns2

void nxrt_register_game_xc3ns2_data() { nxrt::game::set_current(&nxrt::games::xc3ns2::data_info()); }
