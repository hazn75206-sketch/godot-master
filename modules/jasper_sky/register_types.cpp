#include "register_types.h"

#include "core/object/class_db.h"
#include "jasper_gradient_sky_material.h"
#include "jasper_panorama_sky_material.h"
#include "jasper_procedural_sky_material.h"
#include "jasper_skybox_material.h"
#include "skybox.h"
#include "volumetric_clouds_material.h"

void initialize_jasper_sky_module(ModuleInitializationLevel p_level) {
	if (p_level == MODULE_INITIALIZATION_LEVEL_SCENE) {
		GDREGISTER_CLASS(Skybox);
		GDREGISTER_CLASS(JasperSkyboxMaterial);
		GDREGISTER_CLASS(JasperGradientSkyMaterial);
		GDREGISTER_CLASS(JasperProceduralSkyMaterial);
		GDREGISTER_CLASS(JasperPanoramaSkyMaterial);
		GDREGISTER_CLASS(VolumetricCloudsMaterial);
	}
}

void uninitialize_jasper_sky_module(ModuleInitializationLevel p_level) {
	if (p_level == MODULE_INITIALIZATION_LEVEL_SCENE) {
		JasperSkyboxMaterial::cleanup_shader();
		JasperGradientSkyMaterial::cleanup_shader();
		JasperProceduralSkyMaterial::cleanup_shader();
		JasperPanoramaSkyMaterial::cleanup_shader();
		VolumetricCloudsMaterial::cleanup_shader();
	}
}
