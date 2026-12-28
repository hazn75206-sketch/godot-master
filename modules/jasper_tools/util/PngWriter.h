// SPDX-License-Identifier: MIT
#pragma once

#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <vector>

namespace jasperengine::editor {

bool writePng(const std::filesystem::path &p_path, int p_width, int p_height, int p_channels, const void *p_pixels, int p_stride);
bool encodePngBytes(int p_width, int p_height, int p_channels, const void *p_pixels, int p_stride, std::vector<unsigned char> &r_out);

} // namespace jasperengine::editor
