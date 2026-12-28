// SPDX-License-Identifier: MIT
#include "modules/godot_mcp/mcp_tools.h"
#include "modules/godot_mcp/mcp_server.h"

#include "core/config/project_settings.h"
#include "core/crypto/crypto_core.h"
#include "core/io/file_access.h"
#include "core/io/image.h"
#include "core/io/json.h"
#include "core/string/ustring.h"
#include "core/variant/dictionary.h"
#include "core/variant/array.h"

#include "editor/sprite_core.h"
#include "draw/SpriteDoc.h"
#include "draw/SpriteEdit.h"
#include "pixelart/aseprite/AsepriteDocument.h"

#include "json.hpp"

#include <cstring>
#include <filesystem>
#include <string>
#include <vector>

namespace {

namespace pixelart = jasperengine::editor::pixelart;

using namespace jasper_tools;

std::string _str(const String &p_value) {
	const CharString utf8 = p_value.utf8();
	return std::string(utf8.get_data(), utf8.length());
}

String _gstr(const std::string &p_value) {
	return String::utf8(p_value.data(), static_cast<int>(p_value.size()));
}

String _resolve_project_path(const String &p_path) {
	if (p_path.begins_with("res://") || p_path.begins_with("user://") || p_path.begins_with("/")) {
		return ProjectSettings::get_singleton()->globalize_path(p_path);
	}
	return ProjectSettings::get_singleton()->globalize_path("res://" + p_path);
}

std::filesystem::path _fs_path(const String &p_path) {
	return std::filesystem::path(_str(_resolve_project_path(p_path)));
}

nlohmann::json _variant_to_json(const Variant &p_value) {
	switch (p_value.get_type()) {
		case Variant::NIL:
			return nullptr;
		case Variant::BOOL:
			return static_cast<bool>(p_value);
		case Variant::INT:
			return static_cast<int64_t>(p_value);
		case Variant::FLOAT:
			return static_cast<double>(p_value);
		case Variant::STRING:
		case Variant::STRING_NAME:
			return _str(p_value);
		case Variant::DICTIONARY: {
			Dictionary dict = p_value;
			nlohmann::json object = nlohmann::json::object();
			const Array keys = dict.keys();
			for (int i = 0; i < keys.size(); i++) {
				const Variant key = keys[i];
				object[_str(String(keys[i]))] = _variant_to_json(dict[key]);
			}
			return object;
		}
		case Variant::ARRAY: {
			Array array = p_value;
			nlohmann::json out = nlohmann::json::array();
			for (int i = 0; i < array.size(); i++) {
				out.push_back(_variant_to_json(array[i]));
			}
			return out;
		}
		default:
			return _str(String(p_value));
	}
}

Variant _json_result(const nlohmann::json &p_json, const String &p_summary = String()) {
	Dictionary ret;
	Array content;
	if (!p_summary.is_empty()) {
		content.append(Dictionary{ { "type", "text" }, { "text", p_summary } });
	}
	content.append(Dictionary{ { "type", "text" }, { "text", _gstr(p_json.dump(2)) } });
	ret["content"] = content;
	const String text = _gstr(p_json.dump());
	Variant parsed = JSON::parse_string(text);
	if (parsed.get_type() != Variant::NIL) {
		ret["structuredContent"] = parsed;
	}
	ret["isError"] = false;
	return ret;
}

Variant _error_result(const pixelart::PixelProblem &p_problem, int p_op_index = -1) {
	nlohmann::json error = problemJson(p_problem);
	if (p_op_index >= 0) {
		error["op_index"] = p_op_index;
	}
	String message = _gstr(p_problem.kind + ": " + p_problem.message);
	if (!p_problem.fix.empty()) {
		message += " Fix: " + _gstr(p_problem.fix);
	}
	Dictionary ret;
	ret["content"] = Array{ Dictionary{ { "type", "text" }, { "text", message } }, Dictionary{ { "type", "text" }, { "text", _gstr(error.dump(2)) } } };
	Variant parsed_error = JSON::parse_string(_gstr(error.dump()));
	ret["structuredContent"] = Dictionary{ { "error", parsed_error } };
	ret["isError"] = true;
	return ret;
}

pixelart::PixelImage _render_for_frame(const pixelart::draw::SpriteDoc &p_sprite, int p_frame) {
	if (p_sprite.isPng()) {
		pixelart::aseprite::RenderOptions options;
		return pixelart::aseprite::renderFrame(p_sprite.doc, 0, options);
	}
	return pixelart::aseprite::renderFrame(p_sprite.doc, p_frame);
}

Variant _image_result(const pixelart::PixelImage &p_image, const nlohmann::json &p_meta) {
	Vector<uint8_t> pixels;
	pixels.resize(static_cast<int>(p_image.pixels().size()));
	std::memcpy(pixels.ptrw(), p_image.pixels().data(), p_image.pixels().size());
	Ref<Image> image = Image::create_from_data(p_image.width(), p_image.height(), false, Image::FORMAT_RGBA8, pixels);
	PackedByteArray png = image->save_png_to_buffer();
	const String b64 = CryptoCore::b64_encode_str(png.ptr(), png.size());
	Dictionary ret;
	Array content;
	content.append(Dictionary{ { "type", "text" }, { "text", _gstr(p_meta.dump(2)) } });
	Dictionary img;
	img["type"] = "image";
	img["data"] = b64;
	img["mimeType"] = "image/png";
	content.append(img);
	ret["content"] = content;
	ret["isError"] = false;
	return ret;
}

Dictionary _schema(const std::vector<String> &p_required, const std::vector<String> &p_optional = {}) {
	Dictionary props;
	for (const String &key : p_required) {
		props[key] = Dictionary{ { "type", "string" } };
	}
	for (const String &key : p_optional) {
		props[key] = Dictionary{};
	}
	Array required;
	for (const String &key : p_required) {
		required.append(key);
	}
	return Dictionary{ { "type", "object" }, { "properties", props }, { "required", required } };
}

// ------------------------------------------------------------------ tools

Variant _tool_sprite_create(const Dictionary &p_args) {
	const String path_arg = p_args.get("path", String());
	if (path_arg.is_empty()) {
		return mcp_tool_ret_error("path wajib diisi");
	}
	const int width = p_args.get("width", 32);
	const int height = p_args.get("height", 32);
	if (width < 1 || width > 16384 || height < 1 || height > 16384) {
		return mcp_tool_ret_error("width/height harus 1..16384");
	}
	const String mode_string = p_args.get("mode", String("rgba"));
	std::string mode = _str(mode_string);
	pixelart::draw::SpriteDoc sprite;
	sprite.kind = pixelart::draw::SpriteKind::Aseprite;
	sprite.doc.width = width;
	sprite.doc.height = height;
	sprite.doc.frameDurations = { 100 };
	if (mode == "indexed") {
		sprite.doc.mode = pixelart::aseprite::ColorMode::Indexed;
		sprite.doc.palette.resize(256);
		sprite.doc.transparentIndex = 0;
	} else if (mode == "grayscale") {
		sprite.doc.mode = pixelart::aseprite::ColorMode::Grayscale;
	} else {
		sprite.doc.mode = pixelart::aseprite::ColorMode::Rgba;
	}
	pixelart::aseprite::Layer layer;
	layer.name = "Layer 1";
	layer.flags = pixelart::aseprite::kLayerVisible | pixelart::aseprite::kLayerEditable | pixelart::aseprite::kLayerBackground;
	sprite.doc.layers.push_back(layer);
	sprite.doc.sortCels();
	const std::filesystem::path path = _fs_path(path_arg);
	pixelart::PixelProblem problem;
	if (!spriteWrite(path, sprite, problem)) {
		return _error_result(problem);
	}
	nlohmann::json result = spriteInfoJson(sprite);
	result["path"] = _str(_resolve_project_path(path_arg));
	return _json_result(result, String("Sprite dibuat: ") + path_arg);
}

Variant _tool_sprite_info(const Dictionary &p_args) {
	const String path_arg = p_args.get("path", String());
	const String resolved = _resolve_project_path(path_arg);
	pixelart::draw::SpriteDoc sprite;
	pixelart::PixelProblem problem;
	if (!spriteRead(_fs_path(path_arg), sprite, problem)) {
		return _error_result(problem);
	}
	nlohmann::json result = spriteInfoJson(sprite);
	nlohmann::json described = pixelart::aseprite::describe(sprite.doc, pixelart::aseprite::Detail::Full);
	result["aseprite"] = described;
	result["path"] = _str(resolved);
	return _json_result(result);
}

Variant _tool_sprite_read_pixels(const Dictionary &p_args) {
	const String path_arg = p_args.get("path", String());
	pixelart::draw::SpriteDoc sprite;
	pixelart::PixelProblem problem;
	if (!spriteRead(_fs_path(path_arg), sprite, problem, false)) {
		return _error_result(problem);
	}
	const int frame = CLAMP(int(p_args.get("frame", 1)), 1, MAX(1, sprite.doc.frameCount())) - 1;
	const int layer = int(p_args.get("layer", -1));
	pixelart::IntRect rect{ 0, 0, 0, 0 };
	if (p_args.has("rect")) {
		Array r = p_args["rect"];
		if (r.size() == 4) {
			rect = { int(r[0]), int(r[1]), int(r[2]), int(r[3]) };
		}
	} else {
		const int x = int(p_args.get("x", 0));
		const int y = int(p_args.get("y", 0));
		const int w = int(p_args.get("width", 0));
		const int h = int(p_args.get("height", 0));
		if (w > 0 && h > 0) {
			rect = { x, y, w, h };
		}
	}
	if (rect.w * rect.h > 1048576) {
		return mcp_tool_ret_error("area terlalu besar; baca maksimal 1.048.576 piksel");
	}
	return _json_result(pixelsJson(sprite, frame, layer, rect, MAX(1, int(p_args.get("scale", 1)))));
}

Variant _tool_sprite_edit(const Dictionary &p_args) {
	const String path_arg = p_args.get("path", String());
	if (path_arg.is_empty()) {
		return mcp_tool_ret_error("path wajib diisi");
	}
	pixelart::draw::SpriteDoc sprite;
	pixelart::PixelProblem problem;
	if (!spriteRead(_fs_path(path_arg), sprite, problem)) {
		return _error_result(problem);
	}
	nlohmann::json request = nlohmann::json::object();
	if (p_args.has("ops")) {
		request["ops"] = _variant_to_json(p_args["ops"]);
	} else if (p_args.has("request")) {
		request = _variant_to_json(p_args["request"]);
	} else {
		return mcp_tool_ret_error("ops wajib diisi (array operasi)");
	}
	for (const char *key : { "frame", "layer", "symmetry" }) {
		if (p_args.has(key)) {
			request[key] = _variant_to_json(p_args[key]);
		}
	}
	pixelart::draw::EditResult edit;
	int op_index = -1;
	if (!spriteApplyOps(sprite, request, edit, problem, op_index)) {
		return _error_result(problem, op_index);
	}
	const bool dry_run = bool(p_args.get("dry_run", false));
	if (!dry_run) {
		if (!spriteWrite(_fs_path(path_arg), sprite, problem)) {
			return _error_result(problem);
		}
	}
	nlohmann::json result = editResultJson(edit);
	result["dry_run"] = dry_run;
	result["saved"] = !dry_run;
	return _json_result(result, _gstr(editResultJson(edit).dump()));
}

Variant _tool_sprite_render(const Dictionary &p_args) {
	const String path_arg = p_args.get("path", String());
	pixelart::draw::SpriteDoc sprite;
	pixelart::PixelProblem problem;
	if (!spriteRead(_fs_path(path_arg), sprite, problem, false)) {
		return _error_result(problem);
	}
	int frame = CLAMP(int(p_args.get("frame", 1)), 1, MAX(1, sprite.doc.frameCount())) - 1;
	pixelart::PixelImage image = _render_for_frame(sprite, frame);
	if (image.empty()) {
		return mcp_tool_ret_error("frame kosong atau di luar jangkauan");
	}
	const int scale = CLAMP(int(p_args.get("scale", 8)), 1, 32);
	pixelart::PixelImage scaled = image;
	if (scale > 1) {
		scaled = pixelart::PixelImage(image.width() * scale, image.height() * scale);
		std::vector<uint8_t> px(static_cast<size_t>(scaled.width()) * scaled.height() * 4);
		for (int y = 0; y < scaled.height(); y++) {
			for (int x = 0; x < scaled.width(); x++) {
				const pixelart::PixelRgba c = image.at(x / scale, y / scale);
				const size_t at = (static_cast<size_t>(y) * scaled.width() + x) * 4;
				px[at] = c[0];
				px[at + 1] = c[1];
				px[at + 2] = c[2];
				px[at + 3] = c[3];
			}
		}
		std::memcpy(scaled.editPixels().data(), px.data(), px.size());
	}
	nlohmann::json meta = { { "frame", frame + 1 }, { "width", image.width() }, { "height", image.height() }, { "scale", scale } };
	if (p_args.has("save_path")) {
		const String save_arg = p_args["save_path"];
		pixelart::PixelProblem save_problem;
		if (!image.savePng(_fs_path(save_arg))) {
			return mcp_tool_ret_error("gagal menulis PNG");
		}
		meta["saved"] = _str(_resolve_project_path(save_arg));
	}
	return _image_result(scaled, meta);
}

Variant _tool_sprite_diff(const Dictionary &p_args) {
	const String path_a = p_args.get("path", String());
	const String path_b = p_args.get("other", String());
	pixelart::draw::SpriteDoc a;
	pixelart::draw::SpriteDoc b;
	pixelart::PixelProblem problem;
	if (!spriteRead(_fs_path(path_a), a, problem, false) || !spriteRead(_fs_path(path_b), b, problem, false)) {
		return _error_result(problem);
	}
	const int frames = MIN(a.doc.frameCount(), b.doc.frameCount());
	nlohmann::json changed = nlohmann::json::array();
	for (int f = 0; f < frames; f++) {
		const pixelart::PixelImage ia = pixelart::aseprite::renderFrame(a.doc, f);
		const pixelart::PixelImage ib = pixelart::aseprite::renderFrame(b.doc, f);
		if (ia.width() != ib.width() || ia.height() != ib.height()) {
			changed.push_back({ { "frame", f + 1 }, { "error", "size_mismatch" } });
			continue;
		}
		int count = 0;
		for (int y = 0; y < ia.height(); y++) {
			for (int x = 0; x < ia.width(); x++) {
				if (ia.at(x, y) != ib.at(x, y)) {
					count++;
				}
			}
		}
		if (count > 0) {
			changed.push_back({ { "frame", f + 1 }, { "pixels", count } });
		}
	}
	nlohmann::json out = { { "frames_compared", frames }, { "changed", changed } };
	return _json_result(out);
}

void jasper_register_mcp_tools(McpServer *p_server) {
	if (!p_server) {
		return;
	}
	p_server->register_tool("create_sprite", "Buat file .aseprite baru. Args: path (res:// atau relatif project), width, height, mode (rgba|indexed|grayscale).", _schema({ "path" }, { "width", "height", "mode" }), _tool_sprite_create);
	p_server->register_tool("get_sprite", "Baca struktur sprite (.aseprite/.ase/.png): layer, frame, tag, slice, palette. Args: path.", _schema({ "path" }), _tool_sprite_info);
	p_server->register_tool("read_sprite_pixels", "Baca piksel sprite sebagai grid teks. Args: path, frame, layer, rect [x,y,w,h], scale.", _schema({ "path" }, { "frame", "layer", "rect", "x", "y", "width", "height", "scale" }), _tool_sprite_read_pixels);
	p_server->register_tool("edit_sprite", "Terapkan batch operasi gambar atomik ke sprite lalu simpan. Args: path, ops (array), frame, layer, symmetry, dry_run.", _schema({ "path", "ops" }, { "frame", "layer", "symmetry", "dry_run", "request" }), _tool_sprite_edit);
	p_server->register_tool("render_sprite", "Render frame sprite ke PNG (base64 image). Args: path, frame, scale, save_path.", _schema({ "path" }, { "frame", "scale", "save_path" }), _tool_sprite_render);
	p_server->register_tool("diff_sprite", "Bandingkan dua sprite per frame. Args: path, other.", _schema({ "path", "other" }), _tool_sprite_diff);
}

} // namespace

void jasper_register_normal_tools(McpServer *p_server);

void jasper_tools_register_mcp(McpServer *p_server) {
	jasper_register_mcp_tools(p_server);
	jasper_register_normal_tools(p_server);
}
