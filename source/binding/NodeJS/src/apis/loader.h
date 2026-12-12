#pragma once

#include <map>
#include <string>

#include "../foundation/spec.h"

maajs::ObjectType load_global(maajs::EnvType env);

maajs::ValueType load_job(maajs::EnvType env);

maajs::ValueType load_resource(maajs::EnvType env);

maajs::ValueType load_image_job(maajs::EnvType env);
maajs::ValueType load_controller(maajs::EnvType env);
maajs::ValueType load_adb_controller(maajs::EnvType env);
maajs::ValueType load_harmonyos_controller(maajs::EnvType env);
maajs::ValueType load_browser_controller(maajs::EnvType env);
maajs::ValueType load_ios_controller(maajs::EnvType env);
maajs::ValueType load_ipc_controller(maajs::EnvType env);
maajs::ValueType load_win32_controller(maajs::EnvType env);
maajs::ValueType load_macos_controller(maajs::EnvType env);
maajs::ValueType load_playcover_controller(maajs::EnvType env);
maajs::ValueType load_dbg_controller(maajs::EnvType env);
maajs::ValueType load_replay_controller(maajs::EnvType env);
maajs::ValueType load_record_controller(maajs::EnvType env);
maajs::ValueType load_gamepad_controller(maajs::EnvType env);
maajs::ValueType load_wlroots_controller(maajs::EnvType env);
maajs::ValueType load_kwin_controller(maajs::EnvType env);
maajs::ValueType load_linux_controller(maajs::EnvType env);
maajs::ValueType load_custom_controller(maajs::EnvType env);

maajs::ValueType load_task_job(maajs::EnvType env);
maajs::ValueType load_tasker(maajs::EnvType env);

maajs::ValueType load_context(maajs::EnvType env);

maajs::ValueType load_client(maajs::EnvType env);
maajs::ValueType load_server(maajs::EnvType env);
maajs::ValueType load_plugin(maajs::EnvType env);

std::map<std::string, maajs::ValueType> load_constant(maajs::EnvType env);

#ifdef MAA_JS_IMPL_IS_QUICKJS
void init_module_maa(JSContext* ctx);
void init_module_sys(JSContext* ctx);
#endif
