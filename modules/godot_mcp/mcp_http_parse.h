#ifndef GODOT_MCP_HTTP_PARSE_H
#define GODOT_MCP_HTTP_PARSE_H

// Parser request HTTP/1.1 yang bekerja pada BYTE, bukan karakter: Content-Length
// dan ukuran chunk dihitung dalam byte, dan karakter UTF-8 bisa terpotong di
// antara dua paket TCP. Konversi ke String baru dilakukan setelah lengkap.

#include <cstddef>
#include <string>

namespace mcp_parse {

constexpr size_t MAX_HEADER_BYTES = 64 * 1024;
constexpr size_t MAX_BODY_BYTES = 32 * 1024 * 1024;

enum Result {
	NEED_MORE,
	COMPLETE,
	BAD,
};

struct Request {
	std::string head; // request line + header, tanpa "\r\n\r\n".
	std::string body;
	bool headers_done = false;
	bool chunked = false;
	bool in_trailer = false;
	size_t content_length = 0;
};

inline std::string lower(std::string s) {
	for (char &c : s) {
		if (c >= 'A' && c <= 'Z') {
			c = c - 'A' + 'a';
		}
	}
	return s;
}

inline std::string trim(const std::string &s) {
	size_t a = s.find_first_not_of(" \t\r");
	if (a == std::string::npos) {
		return std::string();
	}
	size_t b = s.find_last_not_of(" \t\r");
	return s.substr(a, b - a + 1);
}

inline bool parse_size(const std::string &s, unsigned base, size_t &r_out) {
	if (s.empty()) {
		return false;
	}
	size_t v = 0;
	for (char c : s) {
		unsigned d;
		if (c >= '0' && c <= '9') {
			d = c - '0';
		} else if (c >= 'a' && c <= 'f') {
			d = c - 'a' + 10;
		} else if (c >= 'A' && c <= 'F') {
			d = c - 'A' + 10;
		} else {
			return false;
		}
		if (d >= base) {
			return false;
		}
		v = v * base + d;
		if (v > MAX_BODY_BYTES) {
			return false;
		}
	}
	r_out = v;
	return true;
}

// Memakan byte dari r_buf. Sisa (request berikutnya) tetap ada di r_buf.
inline Result feed(Request &r, std::string &r_buf) {
	if (!r.headers_done) {
		size_t end = r_buf.find("\r\n\r\n");
		if (end == std::string::npos) {
			return r_buf.size() > MAX_HEADER_BYTES ? BAD : NEED_MORE;
		}
		if (end > MAX_HEADER_BYTES) {
			return BAD;
		}
		r.head = r_buf.substr(0, end);
		r_buf.erase(0, end + 4);
		r.headers_done = true;

		size_t pos = r.head.find('\n');
		while (pos != std::string::npos) {
			size_t next = r.head.find('\n', pos + 1);
			std::string line = r.head.substr(pos + 1, next == std::string::npos ? std::string::npos : next - pos - 1);
			pos = next;
			size_t colon = line.find(':');
			if (colon == std::string::npos) {
				continue;
			}
			std::string name = lower(trim(line.substr(0, colon)));
			std::string value = trim(line.substr(colon + 1));
			if (name == "content-length") {
				if (!parse_size(value, 10, r.content_length)) {
					return BAD;
				}
			} else if (name == "transfer-encoding" && lower(value).find("chunked") != std::string::npos) {
				r.chunked = true;
			}
		}
	}

	if (!r.chunked) {
		if (r_buf.size() < r.content_length) {
			return NEED_MORE;
		}
		r.body = r_buf.substr(0, r.content_length);
		r_buf.erase(0, r.content_length);
		return COMPLETE;
	}

	while (true) {
		size_t crlf = r_buf.find("\r\n");
		if (crlf == std::string::npos) {
			return r_buf.size() > MAX_HEADER_BYTES ? BAD : NEED_MORE;
		}
		if (r.in_trailer) {
			r_buf.erase(0, crlf + 2);
			if (crlf == 0) {
				return COMPLETE;
			}
			continue;
		}
		std::string line = r_buf.substr(0, crlf);
		size_t size = 0;
		if (!parse_size(trim(line.substr(0, line.find(';'))), 16, size)) {
			return BAD;
		}
		if (size == 0) {
			r_buf.erase(0, crlf + 2);
			r.in_trailer = true;
			continue;
		}
		if (r.body.size() + size > MAX_BODY_BYTES) {
			return BAD;
		}
		// Baris ukuran baru dibuang setelah seluruh chunk tersedia.
		if (r_buf.size() < crlf + 2 + size + 2) {
			return NEED_MORE;
		}
		if (r_buf.compare(crlf + 2 + size, 2, "\r\n") != 0) {
			return BAD;
		}
		r.body.append(r_buf, crlf + 2, size);
		r_buf.erase(0, crlf + 2 + size + 2);
	}
}

} // namespace mcp_parse

#endif // GODOT_MCP_HTTP_PARSE_H
