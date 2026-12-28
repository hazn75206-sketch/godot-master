// SPDX-License-Identifier: MIT
#pragma once

namespace jasperengine {

class Vector4 {
public:
	float x = 0.0f;
	float y = 0.0f;
	float z = 0.0f;
	float w = 0.0f;

	Vector4() = default;
	Vector4(float p_x, float p_y, float p_z, float p_w) :
			x(p_x), y(p_y), z(p_z), w(p_w) {}
};

} // namespace jasperengine
