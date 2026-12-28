// SPDX-License-Identifier: MIT
#include "SynthImage.h"

namespace jasperengine::editor::texsynth {

Image Image::make(int p_width, int p_height, int p_channels, int p_bit_depth) {
	Image image;
	if (p_width <= 0 || p_height <= 0 || p_channels < 1 || p_channels > 4 || (p_bit_depth != 8 && p_bit_depth != 16)) {
		return image;
	}
	image.width = p_width;
	image.height = p_height;
	image.channels = p_channels;
	image.bitDepth = p_bit_depth;
	image.data.assign(image.pixelCount() * image.bytesPerPixel(), 0);
	return image;
}

std::string describeFormat(const Image &p_image) {
	static const char *names[5] = { "?", "grey", "grey+alpha", "RGB", "RGBA" };
	const int channels = (p_image.channels >= 1 && p_image.channels <= 4) ? p_image.channels : 0;
	return std::to_string(p_image.bitDepth) + "-bit " + names[channels];
}

static uint16_t read16le(const uint8_t *p_at) {
	return static_cast<uint16_t>(p_at[0] | (p_at[1] << 8));
}

Image toRgba8(const Image &p_image) {
	Image out = Image::make(p_image.width, p_image.height, 4, 8);
	if (out.empty() || p_image.empty()) {
		return out;
	}
	const size_t pixel_count = p_image.pixelCount();
	const int channels = p_image.channels;
	const size_t bpp = p_image.bytesPerPixel();
	for (size_t i = 0; i < pixel_count; i++) {
		const uint8_t *src = p_image.data.data() + i * bpp;
		uint8_t s[4] = { 0, 0, 0, 255 };
		for (int k = 0; k < channels; k++) {
			s[k] = p_image.bitDepth == 16 ? static_cast<uint8_t>((read16le(src + 2 * k) + 128) / 257) : src[k];
		}
		uint8_t *dst = out.data.data() + i * 4;
		if (channels <= 2) {
			dst[0] = dst[1] = dst[2] = s[0];
			dst[3] = channels == 2 ? s[1] : 255;
		} else {
			dst[0] = s[0];
			dst[1] = s[1];
			dst[2] = s[2];
			dst[3] = channels == 4 ? s[3] : 255;
		}
	}
	return out;
}

} // namespace jasperengine::editor::texsynth
