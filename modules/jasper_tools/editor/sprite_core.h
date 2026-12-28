// SPDX-License-Identifier: MIT
#pragma once

#include "draw/SpriteDoc.h"
#include "draw/SpriteEdit.h"
#include "pixelart/PixelProblem.h"

#include "json.hpp"

#include <filesystem>
#include <string>

namespace pixelart = jasperengine::editor::pixelart;

namespace jasper_tools {

bool spriteRead(const std::filesystem::path &p_path, pixelart::draw::SpriteDoc &r_sprite, pixelart::PixelProblem &r_problem, bool p_provenance = true);
bool spriteWrite(const std::filesystem::path &p_path, const pixelart::draw::SpriteDoc &p_sprite, pixelart::PixelProblem &r_problem);
bool spriteApplyOps(pixelart::draw::SpriteDoc &r_sprite, const nlohmann::json &p_request, pixelart::draw::EditResult &r_result, pixelart::PixelProblem &r_problem, int &r_op_index);

nlohmann::json spriteInfoJson(const pixelart::draw::SpriteDoc &p_sprite);
nlohmann::json editResultJson(const pixelart::draw::EditResult &p_result);
nlohmann::json problemJson(const pixelart::PixelProblem &p_problem);
nlohmann::json pixelsJson(const pixelart::draw::SpriteDoc &p_sprite, int p_frame, int p_layer, pixelart::IntRect p_rect, int p_scale = 1);

std::string spriteHexColor(const pixelart::PixelRgba &p_color);

} // namespace jasper_tools
