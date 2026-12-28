// SPDX-License-Identifier: MIT
#include "PngWriter.h"

#include "io/AtomicFile.h"
#include "stb_image_write.h"

namespace jasperengine::editor {

static void append_png(void *p_context, void *p_data, int p_size) {
	auto *out = static_cast<std::vector<unsigned char> *>(p_context);
	const unsigned char *bytes = static_cast<const unsigned char *>(p_data);
	out->insert(out->end(), bytes, bytes + p_size);
}

bool encodePngBytes(int p_width, int p_height, int p_channels, const void *p_pixels, int p_stride, std::vector<unsigned char> &r_out) {
	r_out.clear();
	if (p_width <= 0 || p_height <= 0 || p_channels < 1 || p_channels > 4 || p_pixels == nullptr) {
		return false;
	}
	if (!stbi_write_png_to_func(append_png, &r_out, p_width, p_height, p_channels, p_pixels, p_stride) || r_out.empty()) {
		r_out.clear();
		return false;
	}
	return true;
}

bool writePng(const std::filesystem::path &p_path, int p_width, int p_height, int p_channels, const void *p_pixels, int p_stride) {
	std::vector<unsigned char> bytes;
	if (!encodePngBytes(p_width, p_height, p_channels, p_pixels, p_stride, bytes)) {
		return false;
	}
	return jasperengine::io::writeFileAtomic(p_path, std::string_view(reinterpret_cast<const char *>(bytes.data()), bytes.size())).ok();
}

} // namespace jasperengine::editor
