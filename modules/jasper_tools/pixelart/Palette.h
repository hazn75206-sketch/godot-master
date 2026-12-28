// SPDX-License-Identifier: MIT
#pragma once

#include "pixelart/PixelColor.h"
#include "pixelart/Rgba8.h"

#include <string>
#include <string_view>
#include <vector>

namespace jasperengine::pixelart {

struct PaletteRamp {
	std::string name;
	std::vector<uint16_t> colors;
	float cycle = 0.0f;
};

struct Palette {
	std::string name;
	std::vector<Rgba8> colors;
	std::vector<PaletteRamp> ramps;
	int transparent = -1;

	std::vector<Rgba8> rampColors(std::string_view p_name, int p_steps = 0) const {
		std::vector<Rgba8> out;
		for (const PaletteRamp &ramp : ramps) {
			if (ramp.name != p_name) {
				continue;
			}
			for (uint16_t index : ramp.colors) {
				if (index < colors.size()) {
					out.push_back(colors[index]);
				}
			}
			if (p_steps > 0 && out.size() > 1) {
				std::vector<Rgba8> fitted;
				for (int i = 0; i < p_steps; i++) {
					const double t = p_steps == 1 ? 0.0 : static_cast<double>(i) / (p_steps - 1);
					const size_t at = static_cast<size_t>(t * (out.size() - 1));
					fitted.push_back(out[at]);
				}
				out.swap(fitted);
			}
			break;
		}
		return out;
	}
};

} // namespace jasperengine::pixelart
