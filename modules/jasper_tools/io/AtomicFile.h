// SPDX-License-Identifier: MIT
#pragma once

#include <filesystem>
#include <fstream>
#include <string>
#include <string_view>

namespace jasperengine::io {

struct WriteResult {
	std::string message;
	bool ok() const { return message.empty(); }
};

inline WriteResult writeFileAtomic(const std::filesystem::path &p_target, std::string_view p_bytes) {
	std::error_code ec;
	const std::filesystem::path parent = p_target.parent_path();
	if (!parent.empty()) {
		std::filesystem::create_directories(parent, ec);
		if (ec) {
			return { "create parent: " + ec.message() };
		}
	}
	std::filesystem::path temp = p_target;
	temp += ".jt-tmp";
	{
		std::ofstream out(temp, std::ios::binary | std::ios::trunc);
		if (!out) {
			return { "open temp file: " + temp.generic_string() };
		}
		out.write(p_bytes.data(), static_cast<std::streamsize>(p_bytes.size()));
		out.flush();
		if (!out) {
			std::filesystem::remove(temp, ec);
			return { "write temp file: " + temp.generic_string() };
		}
	}
	std::filesystem::rename(temp, p_target, ec);
	if (ec) {
		std::error_code ignored;
		std::filesystem::remove(p_target, ignored);
		std::filesystem::rename(temp, p_target, ec);
	}
	if (ec) {
		std::filesystem::remove(temp, ec);
		return { "replace target: " + p_target.generic_string() };
	}
	return {};
}

} // namespace jasperengine::io
