// As platform_builders.py's register_platform_apis_builder writes it.
#include "platform/register_platform_apis.h"

#include "platform/android/api/api.h"
#include "platform/ios/api/api.h"
#include "platform/visionos/api/api.h"
#include "platform/web/api/api.h"

void register_platform_apis() {
	register_android_api();
	register_ios_api();
	register_visionos_api();
	register_web_api();
}

void unregister_platform_apis() {
	unregister_android_api();
	unregister_ios_api();
	unregister_visionos_api();
	unregister_web_api();
}
