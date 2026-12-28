// SPDX-License-Identifier: MIT
#pragma once

#include <cstddef>
#include <cstdint>
#include <string>
#include <vector>

namespace jasperengine::editor::texsynth {

struct Image {
	int width = 0;
	int height = 0;
	int channels = 0;
	int bitDepth = 8;
	std::vector<uint8_t> data;

	bool empty() const { return width <= 0 || height <= 0 || data.empty(); }
	size_t bytesPerPixel() const { return static_cast<size_t>(channels) * (bitDepth / 8); }
	size_t pixelCount() const { return static_cast<size_t>(width) * static_cast<size_t>(height); }
	const uint8_t *pixel(int p_x, int p_y) const { return data.data() + (static_cast<size_t>(p_y) * width + p_x) * bytesPerPixel(); }
	uint8_t *pixel(int p_x, int p_y) { return data.data() + (static_cast<size_t>(p_y) * width + p_x) * bytesPerPixel(); }
	bool sameFormat(const Image &p_other) const { return channels == p_other.channels && bitDepth == p_other.bitDepth; }

	static Image make(int p_width, int p_height, int p_channels, int p_bit_depth);
};

std::string describeFormat(const Image &p_image);
Image toRgba8(const Image &p_image);

} // namespace jasperengine::editor::texsynth
