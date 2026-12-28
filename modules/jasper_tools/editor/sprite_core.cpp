// SPDX-License-Identifier: MIT
#include "sprite_core.h"

#include "io/AtomicFile.h"
#include "pixelart/aseprite/AsepriteDocument.h"

#include <fstream>
#include <iterator>

#include <algorithm>
#include <cstdio>

namespace jasper_tools {

namespace ase = pixelart::aseprite;
namespace draw = pixelart::draw;
namespace jpixel = jasperengine::pixelart;
using pixelart::IntRect;
using pixelart::PixelProblem;
using pixelart::PixelRgba;

nlohmann::json problemJson(const PixelProblem &p_problem) {
	nlohmann::json j = { { "kind", p_problem.kind }, { "message", p_problem.message }, { "fix", p_problem.fix } };
	if (!p_problem.field.empty()) {
		j["field"] = p_problem.field;
	}
	return j;
}

std::string spriteHexColor(const PixelRgba &p_color) {
	char buffer[16];
	std::snprintf(buffer, sizeof(buffer), "#%02x%02x%02x%02x", p_color[0], p_color[1], p_color[2], p_color[3]);
	return buffer;
}

bool spriteRead(const std::filesystem::path &p_path, draw::SpriteDoc &r_sprite, PixelProblem &r_problem, bool p_provenance) {
	if (!draw::isSpritePath(p_path)) {
		r_problem = { "not_a_sprite", "path", "not an .aseprite, .ase or .png file", "pass a sprite file" };
		return false;
	}
	std::ifstream in(p_path, std::ios::binary);
	if (!in) {
		r_problem = { "not_found", "path", "cannot open " + p_path.generic_string(), "check the path" };
		return false;
	}
	std::vector<uint8_t> bytes((std::istreambuf_iterator<char>(in)), std::istreambuf_iterator<char>());
	return draw::decodeSprite(p_path, bytes, r_sprite, r_problem, p_provenance);
}

bool spriteWrite(const std::filesystem::path &p_path, const draw::SpriteDoc &p_sprite, PixelProblem &r_problem) {
	PixelProblem refusal = draw::editRefusal(p_sprite);
	if (!refusal.empty()) {
		r_problem = refusal;
		return false;
	}
	std::vector<uint8_t> bytes;
	if (!draw::encodeSprite(p_sprite, bytes, r_problem)) {
		return false;
	}
	jasperengine::io::WriteResult written = jasperengine::io::writeFileAtomic(p_path,
			std::string_view(reinterpret_cast<const char *>(bytes.data()), bytes.size()));
	if (!written.ok()) {
		r_problem = { "write_error", "path", "could not write " + p_path.generic_string() + ": " + written.message, "check the folder is writable" };
		return false;
	}
	return true;
}

bool spriteApplyOps(draw::SpriteDoc &r_sprite, const nlohmann::json &p_request, draw::EditResult &r_result, PixelProblem &r_problem, int &r_op_index) {
	r_op_index = -1;
	if (!p_request.is_object() || !p_request.contains("ops")) {
		r_problem = { "bad_request", "ops", "request must hold ops as an array", "pass {ops: [...]}" };
		return false;
	}
	draw::EditRequest request;
	request.ops = p_request["ops"];
	if (p_request.contains("frame")) {
		request.frame = p_request["frame"];
	}
	if (p_request.contains("layer")) {
		request.layer = p_request["layer"];
	}
	if (p_request.contains("symmetry")) {
		request.symmetry = p_request["symmetry"];
	}
	if (!draw::validateOps(request.ops, r_problem, r_op_index)) {
		return false;
	}
	PixelProblem refusal = draw::editRefusal(r_sprite);
	if (!refusal.empty()) {
		r_problem = refusal;
		return false;
	}
	draw::SpriteDoc working = r_sprite;
	draw::EditEnv env;
	env.loadPalette = [](const std::string &, jpixel::Palette &, PixelProblem &p_problem) {
		p_problem = { "not_found", "asset", "palette assets are not available in this build", "pass colours directly" };
		return false;
	};
	env.findRamp = [](const std::string &, std::string &p_known) {
		p_known.clear();
		return std::vector<PixelRgba>();
	};
	if (!draw::applyOps(working, request, env, r_result, r_problem, r_op_index)) {
		return false;
	}
	r_sprite = std::move(working);
	return true;
}

nlohmann::json editResultJson(const draw::EditResult &p_result) {
	nlohmann::json j;
	j["pixels"] = p_result.pixels;
	j["applied"] = p_result.applied;
	j["structure_changed"] = p_result.structureChanged;
	j["changed"] = nlohmann::json::array();
	for (const draw::DirtyRect &d : p_result.changed) {
		j["changed"].push_back({ { "frame", d.frame + 1 }, { "layer", d.layer }, { "rect", { d.rect.x, d.rect.y, d.rect.w, d.rect.h } } });
	}
	j["warnings"] = nlohmann::json::array();
	for (const draw::EditWarning &w : p_result.warnings) {
		j["warnings"].push_back({ { "kind", w.kind }, { "message", w.message }, { "op_index", w.opIndex } });
	}
	j["ops"] = p_result.opKinds;
	return j;
}

nlohmann::json spriteInfoJson(const draw::SpriteDoc &p_sprite) {
	const ase::Document &doc = p_sprite.doc;
	nlohmann::json j;
	j["size"] = { doc.width, doc.height };
	j["mode"] = ase::colorModeName(doc.mode);
	j["frame_count"] = doc.frameCount();
	j["layers"] = nlohmann::json::array();
	for (int i = 0; i < static_cast<int>(doc.layers.size()); i++) {
		const ase::Layer &l = doc.layers[static_cast<size_t>(i)];
		nlohmann::json lj = { { "index", i }, { "name", doc.layerPath(i) }, { "visible", l.visible() } };
		if (l.isGroup()) {
			lj["kind"] = "group";
		} else if (l.type == ase::LayerType::Tilemap) {
			lj["kind"] = "tilemap";
		} else {
			lj["kind"] = "image";
		}
		lj["opacity"] = l.opacity;
		lj["blend_mode"] = ase::blendModeName(l.blend);
		j["layers"].push_back(lj);
	}
	j["frames"] = nlohmann::json::array();
	for (int i = 0; i < doc.frameCount(); i++) {
		j["frames"].push_back({ { "frame", i + 1 }, { "duration_ms", doc.frameDurations[static_cast<size_t>(i)] } });
	}
	j["tags"] = nlohmann::json::array();
	for (const ase::Tag &t : doc.tags) {
		j["tags"].push_back({ { "name", t.name }, { "from", t.from + 1 }, { "to", t.to + 1 }, { "direction", ase::tagDirectionName(t.direction) }, { "repeat", t.repeat } });
	}
	j["slices"] = nlohmann::json::array();
	for (const ase::Slice &s : doc.slices) {
		j["slices"].push_back(s.name);
	}
	j["palette"] = nlohmann::json::array();
	for (const ase::PaletteEntry &entry : doc.palette) {
		j["palette"].push_back(spriteHexColor(entry.color));
	}
	return j;
}

nlohmann::json pixelsJson(const draw::SpriteDoc &p_sprite, int p_frame, int p_layer, IntRect p_rect, int p_scale) {
	const ase::Document &doc = p_sprite.doc;
	if (p_frame < 0 || p_frame >= doc.frameCount()) {
		return nlohmann::json();
	}
	pixelart::PixelImage image;
	if (p_layer < 0) {
		image = ase::renderFrame(doc, p_frame);
	} else {
		image = draw::celCanvas(doc, p_layer, p_frame);
	}
	if (p_rect.w <= 0 || p_rect.h <= 0) {
		p_rect = { 0, 0, image.width(), image.height() };
	}
	const int scale = std::max(1, p_scale);
	nlohmann::json rows = nlohmann::json::array();
	for (int y = 0; y < p_rect.h; y++) {
		std::string row;
		for (int x = 0; x < p_rect.w; x++) {
			const PixelRgba c = image.at(p_rect.x + x, p_rect.y + y);
			for (int s = 0; s < scale; s++) {
				char buffer[16];
				if (c[3] == 0) {
					std::snprintf(buffer, sizeof(buffer), ".");
				} else {
					std::snprintf(buffer, sizeof(buffer), "#%02x%02x%02x", c[0], c[1], c[2]);
				}
				row += buffer;
			}
		}
		rows.push_back(row);
	}
	return { { "frame", p_frame + 1 }, { "layer", p_layer }, { "rect", { p_rect.x, p_rect.y, p_rect.w, p_rect.h } }, { "rows", rows } };
}

} // namespace jasper_tools
