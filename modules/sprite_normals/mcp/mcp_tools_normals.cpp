// SPDX-License-Identifier: MIT
#include "modules/godot_mcp/mcp_tools.h"
#include "modules/godot_mcp/mcp_server.h"

#include "core/config/project_settings.h"
#include "core/io/image.h"
#include "core/string/ustring.h"
#include "core/variant/array.h"
#include "core/variant/dictionary.h"

#include "spritenormals/SpriteNormals.h"

#include "json.hpp"

#include <cstring>
#include <string>

namespace {

namespace texsynth = jasperengine::editor::texsynth;
using JasperProblem = jasperengine::editor::spritenormals::Problem;

String path_to_abs(const String &p_path) {
	if (p_path.begins_with("res://") || p_path.begins_with("user://") || p_path.begins_with("/")) {
		return ProjectSettings::get_singleton()->globalize_path(p_path);
	}
	return ProjectSettings::get_singleton()->globalize_path("res://" + p_path);
}

String to_gstr(const std::string &p_s) {
	return String::utf8(p_s.data(), static_cast<int>(p_s.size()));
}

std::string to_std(const String &p_s) {
	const CharString utf8 = p_s.utf8();
	return std::string(utf8.get_data(), utf8.length());
}

nlohmann::json _problem_json(const JasperProblem &p_problem) {
	nlohmann::json j = { { "kind", p_problem.kind }, { "message", p_problem.message }, { "fix", p_problem.fix } };
	if (!p_problem.field.empty()) {
		j["field"] = p_problem.field;
	}
	return j;
}

Dictionary _normal_schema() {
	Dictionary props;
	for (const String &key : { "source", "save_path", "preset", "profile", "edges", "resolution_scale", "soft_edge" }) {
		props[key] = Dictionary{ { "type", "string" } };
	}
	for (const String &key : { "strength", "detail", "smoothing", "volume", "softness", "alpha_threshold", "radius", "gaps_share", "quantize_flat_deg", "quantize_rotation_deg" }) {
		props[key] = Dictionary{ { "type", "number" } };
	}
	for (const String &key : { "height", "directx", "shape_normals" }) {
		props[key] = Dictionary{ { "type", "boolean" } };
	}
	for (const String &key : { "quantize_directions", "quantize_tilts" }) {
		props[key] = Dictionary{ { "type", "integer" } };
	}
	return Dictionary{ { "type", "object" }, { "properties", props }, { "required", Array{ "source" } } };
}

Variant _normal_tool(const Dictionary &p_args) {
	using namespace jasperengine::editor::spritenormals;
	const String source_arg = p_args.get("source", String());
	if (source_arg.is_empty()) {
		return mcp_tool_ret_error("source wajib diisi");
	}
	Ref<Image> color = Image::load_from_file(path_to_abs(source_arg));
	if (color.is_null() || color->is_empty()) {
		return mcp_tool_ret_error("gagal membaca gambar: " + source_arg + " (gunakan PNG atau format gambar yang didukung Godot)");
	}
	color->convert(Image::FORMAT_RGBA8);
	const int color_width = color->get_width();
	const int color_height = color->get_height();
	Vector<uint8_t> rgba = color->get_data();
	if (color_width <= 0 || color_height <= 0 || rgba.size() != color_width * color_height * 4) {
		return mcp_tool_ret_error("format gambar tidak didukung untuk generator normal map");
	}

	const String preset_name = p_args.get("preset", String("default"));
	Settings settings = presetSettings(Preset::Default);
	Preset preset = Preset::Default;
	if (parsePreset(to_std(preset_name), preset)) {
		settings = presetSettings(preset);
	}
	if (p_args.has("profile")) {
		Profile profile = Profile::Auto;
		if (parseProfile(to_std(String(p_args["profile"])), profile)) {
			settings.profile = profile;
		}
	}
	if (p_args.has("edges")) {
		Edges edges = Edges::Transparent;
		if (parseEdges(to_std(String(p_args["edges"])), edges)) {
			settings.edges = edges;
		}
	}
	if (p_args.has("resolution_scale")) {
		ResolutionScale scale = ResolutionScale::Auto;
		if (parseResolutionScale(to_std(String(p_args["resolution_scale"])), scale)) {
			settings.resolutionScale = scale;
		}
	}
	if (p_args.has("soft_edge")) {
		SoftEdge soft = SoftEdge::Auto;
		if (parseSoftEdge(to_std(String(p_args["soft_edge"])), soft)) {
			settings.softEdge = soft;
		}
	}
	if (p_args.has("strength")) settings.strength = float(p_args["strength"]);
	if (p_args.has("detail")) settings.detail = float(p_args["detail"]);
	if (p_args.has("smoothing")) settings.smoothing = float(p_args["smoothing"]);
	if (p_args.has("volume")) settings.volume = float(p_args["volume"]);
	if (p_args.has("softness")) settings.softness = float(p_args["softness"]);
	if (p_args.has("alpha_threshold")) settings.alphaThreshold = float(p_args["alpha_threshold"]);
	if (p_args.has("radius")) settings.radius = float(p_args["radius"]);
	if (p_args.has("height")) settings.height = bool(p_args["height"]);
	if (p_args.has("directx")) settings.directx = bool(p_args["directx"]);
	if (p_args.has("gaps_share")) settings.gaps.share = float(p_args["gaps_share"]);
	if (p_args.has("quantize_directions")) settings.quantize.directions = int(p_args["quantize_directions"]);
	if (p_args.has("quantize_tilts")) settings.quantize.tilts = int(p_args["quantize_tilts"]);
	if (p_args.has("quantize_flat_deg")) settings.quantize.flatDeg = float(p_args["quantize_flat_deg"]);
	if (p_args.has("quantize_rotation_deg")) settings.quantize.rotationDeg = float(p_args["quantize_rotation_deg"]);

	Request request;
	request.color = texsynth::Image::make(color_width, color_height, 4, 8);
	if (request.color.empty()) {
		return mcp_tool_ret_error("gagal menyiapkan gambar");
	}
	std::memcpy(request.color.data.data(), rgba.ptr(), static_cast<size_t>(rgba.size()));
	request.settings = settings;
	request.shapeNormals = bool(p_args.get("shape_normals", false));

	const Result result = generate(request);
	if (result.status != Status::Ok) {
		std::string message;
		for (const Problem &e : result.errors) {
			if (!message.empty()) message += "\n";
			message += e.kind + ": " + e.message;
		}
		return mcp_tool_ret_error(to_gstr(message.empty() ? "generasi normal map gagal" : message));
	}
	String save_arg = p_args.get("save_path", String());
	if (save_arg.is_empty()) {
		save_arg = source_arg.get_basename() + "_normal.png";
	}
	const String out_path = path_to_abs(save_arg);
	Vector<uint8_t> out_bytes;
	out_bytes.resize(static_cast<int>(result.normal.data.size()));
	std::memcpy(out_bytes.ptrw(), result.normal.data.data(), result.normal.data.size());
	Ref<Image> out_image = Image::create_from_data(result.normal.width, result.normal.height, false, Image::FORMAT_RGBA8, out_bytes);
	if (out_image.is_null() || out_image->save_png(out_path) != OK) {
		return mcp_tool_ret_error("gagal menulis normal map ke " + out_path);
	}
	const std::string saved_path = to_std(out_path);
	nlohmann::json out = {
		{ "status", toString(result.status) },
		{ "saved", saved_path },
		{ "size", { result.normal.width, result.normal.height } },
		{ "radius", { result.radiusMin, result.radiusMax } },
		{ "scale", { result.scaleMin, result.scaleMax } },
		{ "warnings", nlohmann::json::array() },
		{ "seconds", result.seconds }
	};
	for (const Problem &w : result.warnings) {
		out["warnings"].push_back(_problem_json(w));
	}
	Dictionary ret;
	Array content;
	content.append(Dictionary{ { "type", "text" }, { "text", to_gstr(out.dump(2)) } });
	ret["content"] = content;
	ret["isError"] = false;
	return ret;
}

} // namespace

void jasper_tools_register_mcp(McpServer *p_server) {
	if (!p_server) {
		return;
	}
	p_server->register_tool("generate_sprite_normals", "Buat normal map dari gambar PNG/JPG/WebP. Args: source, save_path, preset (soft|default|crisp|detailed|chunky|toon|painted|props|tile|stones), strength, detail, smoothing, volume, softness, alpha_threshold, radius, profile, edges, directx, height, gaps_share, quantize_directions, quantize_tilts.", _normal_schema(), _normal_tool);
}
