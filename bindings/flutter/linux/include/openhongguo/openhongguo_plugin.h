#ifndef FLUTTER_PLUGIN_OPENHONGGUO_PLUGIN_H_
#define FLUTTER_PLUGIN_OPENHONGGUO_PLUGIN_H_

#include <flutter_linux/flutter_linux.h>

G_BEGIN_DECLS

#ifdef FLUTTER_PLUGIN_IMPL
#define FLUTTER_PLUGIN_EXPORT __attribute__((visibility("default")))
#else
#define FLUTTER_PLUGIN_EXPORT
#endif

// 注册 openhongguo 的 MethodChannel（dev.openhongguo/flutter）。
// 由 Flutter 生成的 generated_plugin_registrant.cc 调用。
FLUTTER_PLUGIN_EXPORT void openhongguo_plugin_register_with_registrar(
    FlPluginRegistrar* registrar);

G_END_DECLS

#endif  // FLUTTER_PLUGIN_OPENHONGGUO_PLUGIN_H_
