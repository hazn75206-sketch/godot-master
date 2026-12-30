#include "register_types.h"

#include "core/object/class_db.h"
#include "gradient_sky_material.h"
#include "panorama_sky_material.h"
#include "procedural_sky_material.h"
#include "skybox.h"
#include "skybox_material.h"
#include "volumetric_clouds_material.h"

void initialize_sky_module(ModuleInitializationLevel p_level) {
	if (p_level == MODULE_INITIALIZATION_LEVEL_SCENE) {
		GDREGISTER_CLASS(Skybox);
		GDREGISTER_CLASS(SkyboxMaterial);
		GDREGISTER_CLASS(GradientSkyMaterial);
		GDREGISTER_CLASS(SkyProceduralMaterial);
		GDREGISTER_CLASS(SkyPanoramaMaterial);
		GDREGISTER_CLASS(VolumetricCloudsMaterial);
	}
}

void uninitialize_sky_module(ModuleInitializationLevel p_level) {
	if (p_level == MODULE_INITIALIZATION_LEVEL_SCENE) {
		SkyboxMaterial::cleanup_shader();
		GradientSkyMaterial::cleanup_shader();
		SkyProceduralMaterial::cleanup_shader();
		SkyPanoramaMaterial::cleanup_shader();
		VolumetricCloudsMaterial::cleanup_shader();
	}
}
