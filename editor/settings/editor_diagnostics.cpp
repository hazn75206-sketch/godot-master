/**************************************************************************/
/*  editor_diagnostics.cpp                                                */
/**************************************************************************/
/*                         This file is part of:                          */
/*                             GODOT ENGINE                               */
/*                        https://godotengine.org                         */
/**************************************************************************/
/* Copyright (c) 2014-present Godot Engine contributors (see AUTHORS.md). */
/* Copyright (c) 2007-2014 Juan Linietsky, Ariel Manzur.                  */
/*                                                                        */
/* Permission is hereby granted, free of charge, to any person obtaining  */
/* a copy of this software and associated documentation files (the        */
/* "Software"), to deal in the Software without restriction, including    */
/* without limitation the rights to use, copy, modify, merge, publish,    */
/* distribute, sublicense, and/or sell copies of the Software, and to     */
/* permit persons to whom the Software is furnished to do so, subject to  */
/* the following conditions:                                              */
/*                                                                        */
/* The above copyright notice and this permission notice shall be         */
/* included in all copies or substantial portions of the Software.        */
/*                                                                        */
/* THE SOFTWARE IS PROVIDED "AS IS", WITHOUT WARRANTY OF ANY KIND,        */
/* EXPRESS OR IMPLIED, INCLUDING BUT NOT LIMITED TO THE WARRANTIES OF     */
/* MERCHANTABILITY, FITNESS FOR A PARTICULAR PURPOSE AND NONINFRINGEMENT. */
/* IN NO EVENT SHALL THE AUTHORS OR COPYRIGHT HOLDERS BE LIABLE FOR ANY   */
/* CLAIM, DAMAGES OR OTHER LIABILITY, WHETHER IN AN ACTION OF CONTRACT,   */
/* TORT OR OTHERWISE, ARISING FROM, OUT OF OR IN CONNECTION WITH THE      */
/* SOFTWARE OR THE USE OR OTHER DEALINGS IN THE SOFTWARE.                 */
/**************************************************************************/

#include "editor_diagnostics.h"

#include "core/config/engine.h"
#include "core/io/dir_access.h"
#include "core/io/file_access.h"
#include "core/io/logger.h"
#include "core/os/mutex.h"
#include "core/os/os.h"
#include "core/string/print_string.h"
#include "core/templates/vector.h"
#include "core/version.h"

#include <cstdarg>
#include <cstdio>
#include <cstring>

#ifdef ANDROID_ENABLED
#include <fcntl.h>
#include <signal.h>
#include <unistd.h>
#endif

namespace {

constexpr uint64_t DIAG_MAX_LOG_BYTES = 4 * 1024 * 1024;
constexpr int DIAG_LOG_BACKUPS = 3;
constexpr uint64_t DIAG_TAIL_BYTES = 64 * 1024;
constexpr int DIAG_JOURNAL_CAPACITY = 256;

struct DiagnosticsState {
	bool initialized = false;
	bool shutting_down = false;
	bool logger_registered = false;
	String root;
	String log_path;
	String current_report_dir;
	String marker_path;
	String session;
	String mode;
	String version;
	int pid = 0;
	uint64_t start_ms = 0;
	Ref<FileAccess> log_file;
	Vector<String> journal_entries;
	int journal_dropped = 0;
#ifdef ANDROID_ENABLED
	bool crash_handler_installed = false;
	char crash_file_path[1024] = {};
	char crash_tail_path[1024] = {};
	char crash_log_path[1024] = {};
	char crash_session[160] = {};
	char crash_mode[64] = {};
	char crash_version[160] = {};
#endif
};

DiagnosticsState &_state() {
	static DiagnosticsState *state = new DiagnosticsState();
	return *state;
}

Mutex &_mutex() {
	static Mutex *mutex = new Mutex();
	return *mutex;
}

thread_local bool in_diagnostics = false;

String _utc_compact() {
	const OS::DateTime dt = OS::get_singleton()->get_datetime(true);
	return vformat("%04d%02d%02dT%02d%02d%02dZ", dt.year, (int)dt.month, dt.day, dt.hour, dt.minute, dt.second);
}

String _local_timestamp() {
	const OS::DateTime dt = OS::get_singleton()->get_datetime(false);
	return vformat("%04d-%02d-%02d %02d:%02d:%02d", dt.year, (int)dt.month, dt.day, dt.hour, dt.minute, dt.second);
}

String _one_line(String p_text) {
	p_text = p_text.replace("\r", "\\r");
	p_text = p_text.replace("\n", "\\n");
	p_text = p_text.replace("\t", "_");
	return p_text;
}

String _json_escape(const String &p_text) {
	return p_text.replace("\\", "\\\\").replace("\"", "\\\"").replace("\n", "\\n");
}

String _json_string_value(const String &p_json, const String &p_key) {
	const String key = "\"" + p_key + "\"";
	int pos = p_json.find(key);
	if (pos < 0) {
		return String();
	}
	pos = p_json.find(":", pos + key.length());
	if (pos < 0) {
		return String();
	}
	pos = p_json.find("\"", pos + 1);
	if (pos < 0) {
		return String();
	}
	const int end = p_json.find("\"", pos + 1);
	if (end < 0) {
		return String();
	}
	return p_json.substr(pos + 1, end - pos - 1);
}

void _write_text_file_blocking(const String &p_path, const String &p_text) {
	Ref<FileAccess> file = FileAccess::open(p_path, FileAccess::WRITE);
	if (file.is_valid()) {
		file->store_string(p_text);
		file->flush();
		file->close();
	}
}

bool _prepare_root(const String &p_root) {
	if (DirAccess::make_dir_recursive_absolute(p_root.path_join("reports")) != OK) {
		return false;
	}
	if (DirAccess::make_dir_recursive_absolute(p_root.path_join("sessions")) != OK) {
		return false;
	}
	const String probe_path = p_root.path_join(".write_test");
	Ref<FileAccess> probe = FileAccess::open(probe_path, FileAccess::WRITE);
	if (probe.is_null()) {
		return false;
	}
	probe->store_string("ok");
	probe->close();
	probe.unref();
	DirAccess::remove_absolute(probe_path);
	return true;
}

void _rotate_log_locked() {
	DiagnosticsState &s = _state();
	s.log_file.unref();
	if (!FileAccess::exists(s.log_path)) {
		return;
	}
	const String oldest = s.log_path + "." + itos(DIAG_LOG_BACKUPS);
	if (FileAccess::exists(oldest)) {
		DirAccess::remove_absolute(oldest);
	}
	for (int i = DIAG_LOG_BACKUPS - 1; i >= 1; i--) {
		const String from = s.log_path + "." + itos(i);
		const String to = s.log_path + "." + itos(i + 1);
		if (FileAccess::exists(from)) {
			if (FileAccess::exists(to)) {
				DirAccess::remove_absolute(to);
			}
			DirAccess::rename_absolute(from, to);
		}
	}
	DirAccess::rename_absolute(s.log_path, s.log_path + ".1");
}

void _open_log_locked() {
	DiagnosticsState &s = _state();
	Error err = OK;
	if (FileAccess::exists(s.log_path)) {
		s.log_file = FileAccess::open(s.log_path, FileAccess::READ_WRITE, &err);
		if (s.log_file.is_valid()) {
			s.log_file->seek_end();
			if (s.log_file->get_length() > DIAG_MAX_LOG_BYTES) {
				_rotate_log_locked();
				s.log_file = FileAccess::open(s.log_path, FileAccess::WRITE, &err);
			}
		}
	} else {
		s.log_file = FileAccess::open(s.log_path, FileAccess::WRITE, &err);
	}
}

void _write_log_line_locked(const String &p_line, bool p_error) {
	DiagnosticsState &s = _state();
	if (!s.initialized || s.shutting_down || !s.log_file.is_valid()) {
		return;
	}
	if (s.log_file->get_length() > DIAG_MAX_LOG_BYTES) {
		_rotate_log_locked();
		_open_log_locked();
		if (!s.log_file.is_valid()) {
			return;
		}
	}
	String line = _local_timestamp() + (p_error ? " [ERROR] " : " [INFO ] ") + p_line;
	if (!line.ends_with("\n")) {
		line += "\n";
	}
	s.log_file->store_string(line);
	s.log_file->flush();
}

String _journal_header(const DiagnosticsState &p_state) {
	String header = "GodotEngine journal v1\n";
	header += "product: Godot Engine\n";
	header += "version: " + p_state.version + "\n";
	header += "session: " + p_state.session + "\n";
	header += "mode: " + p_state.mode + "\n";
	header += "capacity_entries: " + itos(DIAG_JOURNAL_CAPACITY) + "\n";
	header += "dropped: " + itos(p_state.journal_dropped) + "\n";
	header += "---\n";
	return header;
}

void _rewrite_journal_locked() {
	DiagnosticsState &s = _state();
	if (!s.initialized || s.current_report_dir.is_empty()) {
		return;
	}
	String text = _journal_header(s);
	for (int i = 0; i < s.journal_entries.size(); i++) {
		text += s.journal_entries[i] + "\n";
	}
	_write_text_file_blocking(s.current_report_dir.path_join("journal.txt"), text);
}

void _journal_locked(const String &p_event, const String &p_details) {
	DiagnosticsState &s = _state();
	if (!s.initialized || s.shutting_down) {
		return;
	}
	const uint64_t elapsed_ms = OS::get_singleton()->get_ticks_msec() - s.start_ms;
	const uint64_t frames = Engine::get_singleton() ? Engine::get_singleton()->get_process_frames() : 0;
	String normalized_event = _one_line(p_event);
	if (normalized_event.is_empty()) {
		normalized_event = "event";
	}
	String line = vformat("+%.3f f%d %s", elapsed_ms / 1000.0, (int64_t)frames, normalized_event);
	const String details = _one_line(p_details).strip_edges();
	if (!details.is_empty()) {
		line += " " + details;
	}
	s.journal_entries.push_back(line);
	if (s.journal_entries.size() > DIAG_JOURNAL_CAPACITY) {
		s.journal_entries.remove_at(0);
		s.journal_dropped++;
	}
	_rewrite_journal_locked();
	_write_log_line_locked("[JOURNAL] " + line, false);
}

void _write_session_json_locked(const String &p_dir, const String &p_session, int p_pid, const String &p_started,
		const String &p_mode, const String &p_kind, const String &p_reason) {
	String json = "{\n";
	json += "  \"product\": \"Godot Engine\",\n";
	json += "  \"version\": \"" + _json_escape(String(VERSION_FULL_BUILD)) + "\",\n";
	json += "  \"session\": \"" + _json_escape(p_session) + "\",\n";
	json += "  \"pid\": " + itos(p_pid) + ",\n";
	json += "  \"started_utc\": \"" + _json_escape(p_started) + "\",\n";
	json += "  \"mode\": \"" + _json_escape(p_mode) + "\",\n";
	if (!p_kind.is_empty()) {
		json += "  \"kind\": \"" + _json_escape(p_kind) + "\",\n";
		json += "  \"reason\": \"" + _json_escape(p_reason) + "\"\n";
	} else {
		json += "  \"state\": \"running\"\n";
	}
	json += "}\n";
	_write_text_file_blocking(p_dir.path_join("session.json"), json);
}

void _write_log_tail_to_dir_locked(const String &p_dir) {
	DiagnosticsState &s = _state();
	if (s.log_path.is_empty() || !FileAccess::exists(s.log_path)) {
		return;
	}
	Ref<FileAccess> source = FileAccess::open(s.log_path, FileAccess::READ);
	if (source.is_null()) {
		return;
	}
	const uint64_t length = source->get_length();
	const uint64_t start = length > DIAG_TAIL_BYTES ? length - DIAG_TAIL_BYTES : 0;
	source->seek(start);
	Vector<uint8_t> data;
	data.resize((int)(length - start));
	if (!data.is_empty()) {
		source->get_buffer(data.ptrw(), data.size());
	}
	Ref<FileAccess> target = FileAccess::open(p_dir.path_join("log-tail.txt"), FileAccess::WRITE);
	if (target.is_valid()) {
		if (!data.is_empty()) {
			target->store_buffer(data.ptr(), data.size());
		}
		target->flush();
		target->close();
	}
}

void _sweep_stale_sessions_locked() {
	DiagnosticsState &s = _state();
	const String sessions_dir = s.root.path_join("sessions");
	const PackedStringArray files = DirAccess::get_files_at(sessions_dir);
	for (int i = 0; i < files.size(); i++) {
		const String file_name = files[i];
		if (!file_name.ends_with(".json")) {
			continue;
		}
		const String marker_path = sessions_dir.path_join(file_name);
		const int marker_pid = file_name.get_basename().to_int();
		if (marker_pid <= 0) {
			continue;
		}
		if (marker_pid != s.pid && OS::get_singleton()->is_process_running(marker_pid)) {
			continue;
		}
		const String marker_text = FileAccess::get_file_as_string(marker_path);
		String session = _json_string_value(marker_text, "session");
		if (session.is_empty()) {
			session = "unknown-" + file_name.get_basename();
		}
		String started = _json_string_value(marker_text, "started_utc");
		String mode = _json_string_value(marker_text, "mode");
		const String report_dir = s.root.path_join("reports").path_join(session);
		DirAccess::make_dir_recursive_absolute(report_dir);
		const bool has_crash = FileAccess::exists(report_dir.path_join("crash.txt"));
		const String kind = has_crash ? "crash" : "abnormal_exit";
		const String reason = has_crash ? "native crash report captured; see crash.txt and log-tail.txt" : "process ended without a clean shutdown; see log-tail.txt and journal.txt";
		_write_session_json_locked(report_dir, session, marker_pid, started, mode.is_empty() ? s.mode : mode, kind, reason);
		if (!FileAccess::exists(report_dir.path_join("log-tail.txt"))) {
			_write_log_tail_to_dir_locked(report_dir);
		}
		if (!FileAccess::exists(report_dir.path_join("journal.txt"))) {
			String journal = "GodotEngine journal v1\nproduct: Godot Engine\nversion: " + s.version + "\nsession: " + session + "\n---\n";
			_write_text_file_blocking(report_dir.path_join("journal.txt"), journal);
		}
		DirAccess::remove_absolute(marker_path);
	}
}

void _write_readme_locked() {
	DiagnosticsState &s = _state();
	const String readme = String(
			"Godot Engine diagnostics\n"
			"========================\n\n"
			"Location: Download/GodotEngineDiagnostics (or app user data if Download is unavailable).\n\n"
			"Files:\n"
			"- editor.log: current/most recent session log, rotated to editor.log.1 ... editor.log.3.\n"
			"- reports/<session>/: kept after a crash or abnormal exit.\n"
			"  - crash.txt: signal/fault report written directly by the native crash handler when possible.\n"
			"  - session.json: session metadata and whether it crashed or exited abnormally.\n"
			"  - log-tail.txt: last 64 KiB of editor.log for that session.\n"
			"  - journal.txt: recent editor breadcrumb events (for example Edit All Settings stages).\n"
			"- sessions/<pid>.json: live session markers. Deleted on clean exit.\n\n"
			"Clean sessions have their report folder removed automatically.\n"
			"Start with the newest report folder, then read crash.txt, session.json, log-tail.txt and journal.txt.\n");
	_write_text_file_blocking(s.root.path_join("README.txt"), readme);
}

void _cleanup_current_report_locked() {
	DiagnosticsState &s = _state();
	if (s.current_report_dir.is_empty()) {
		return;
	}
	const PackedStringArray files = DirAccess::get_files_at(s.current_report_dir);
	for (int i = 0; i < files.size(); i++) {
		DirAccess::remove_absolute(s.current_report_dir.path_join(files[i]));
	}
	const PackedStringArray dirs = DirAccess::get_directories_at(s.current_report_dir);
	for (int i = 0; i < dirs.size(); i++) {
		DirAccess::remove_absolute(s.current_report_dir.path_join(dirs[i]));
	}
	DirAccess::remove_absolute(s.current_report_dir);
}

class EditorDiagnosticsLogger : public Logger {
public:
	void logv(const char *p_format, va_list p_list, bool p_err) override _PRINTF_FORMAT_ATTRIBUTE_2_0 {
		if (!should_log(p_err)) {
			return;
		}
		MutexLock lock(_mutex());
		if (in_diagnostics) {
			return;
		}
		in_diagnostics = true;
		char stack_buffer[2048];
		va_list copy;
		va_copy(copy, p_list);
		const int length = vsnprintf(stack_buffer, sizeof(stack_buffer), p_format, copy);
		va_end(copy);
		if (length >= 0) {
			String message;
			if (length < (int)sizeof(stack_buffer)) {
				message = String::utf8(stack_buffer, length);
			} else {
				Vector<char> buffer;
				buffer.resize(length + 1);
				va_list copy_long;
				va_copy(copy_long, p_list);
				vsnprintf(buffer.ptrw(), length + 1, p_format, copy_long);
				va_end(copy_long);
				message = String::utf8(buffer.ptr(), length);
			}
			_write_log_line_locked(message, p_err);
		}
		in_diagnostics = false;
	}
};

#ifdef ANDROID_ENABLED
volatile sig_atomic_t crash_handler_active = 0;

void _copy_raw(char *p_dst, size_t p_cap, const String &p_value) {
	if (p_cap == 0) {
		return;
	}
	const CharString utf8 = p_value.utf8();
	const size_t len = MIN((size_t)utf8.length(), p_cap - 1);
	memcpy(p_dst, utf8.get_data(), len);
	p_dst[len] = 0;
}

size_t _raw_append(char *p_buffer, size_t p_pos, size_t p_cap, const char *p_text) {
	const size_t len = strlen(p_text);
	if (p_pos + len >= p_cap) {
		return p_pos;
	}
	memcpy(p_buffer + p_pos, p_text, len);
	return p_pos + len;
}

size_t _raw_append_uint(char *p_buffer, size_t p_pos, size_t p_cap, uint64_t p_value) {
	char digits[32];
	int count = 0;
	if (p_value == 0) {
		digits[count++] = '0';
	} else {
		while (p_value > 0 && count < (int)sizeof(digits)) {
			digits[count++] = char('0' + (p_value % 10));
			p_value /= 10;
		}
	}
	if (p_pos + count >= p_cap) {
		return p_pos;
	}
	for (int i = count - 1; i >= 0; i--) {
		p_buffer[p_pos++] = digits[i];
	}
	return p_pos;
}

size_t _raw_append_hex(char *p_buffer, size_t p_pos, size_t p_cap, uint64_t p_value) {
	static const char digits[] = "0123456789abcdef";
	char out[16];
	int count = 0;
	if (p_value == 0) {
		out[count++] = '0';
	} else {
		while (p_value > 0 && count < (int)sizeof(out)) {
			out[count++] = digits[p_value & 0xF];
			p_value >>= 4;
		}
	}
	if (p_pos + count >= p_cap) {
		return p_pos;
	}
	for (int i = count - 1; i >= 0; i--) {
		p_buffer[p_pos++] = out[i];
	}
	return p_pos;
}

const char *_signal_name(int p_signal) {
	switch (p_signal) {
		case SIGSEGV:
			return "SIGSEGV";
		case SIGABRT:
			return "SIGABRT";
		case SIGFPE:
			return "SIGFPE";
		case SIGILL:
			return "SIGILL";
		case SIGBUS:
			return "SIGBUS";
		default:
			return "SIGNAL";
	}
}

void _copy_previous_log_tail_raw() {
	DiagnosticsState &s = _state();
	const int input = open(s.crash_log_path, O_RDONLY);
	if (input < 0) {
		return;
	}
	const off_t length = lseek(input, 0, SEEK_END);
	if (length > 0) {
		off_t start = length > (off_t)DIAG_TAIL_BYTES ? length - (off_t)DIAG_TAIL_BYTES : 0;
		lseek(input, start, SEEK_SET);
		const int output = open(s.crash_tail_path, O_WRONLY | O_CREAT | O_TRUNC, 0644);
		if (output >= 0) {
			char buffer[4096];
			ssize_t read_bytes = 0;
			while ((read_bytes = read(input, buffer, sizeof(buffer))) > 0) {
				const char *cursor = buffer;
				ssize_t remaining = read_bytes;
				while (remaining > 0) {
					const ssize_t written = write(output, cursor, remaining);
					if (written <= 0) {
						break;
					}
					cursor += written;
					remaining -= written;
				}
			}
			close(output);
		}
	}
	close(input);
}

void _native_crash_handler(int p_signal, siginfo_t *p_info, void *p_context) {
	(void)p_context;
	const sig_atomic_t previous = crash_handler_active;
	crash_handler_active = 1;
	if (previous == 0) {
		DiagnosticsState &s = _state();
		_copy_previous_log_tail_raw();

		char report[2048];
		size_t pos = 0;
		pos = _raw_append(report, pos, sizeof(report), "GodotEngine crash report v1\n");
		pos = _raw_append(report, pos, sizeof(report), "product: Godot Engine\n");
		pos = _raw_append(report, pos, sizeof(report), "version: ");
		pos = _raw_append(report, pos, sizeof(report), s.crash_version);
		pos = _raw_append(report, pos, sizeof(report), "\nplatform: android\n");
		pos = _raw_append(report, pos, sizeof(report), "mode: ");
		pos = _raw_append(report, pos, sizeof(report), s.crash_mode);
		pos = _raw_append(report, pos, sizeof(report), "\nsession: ");
		pos = _raw_append(report, pos, sizeof(report), s.crash_session);
		pos = _raw_append(report, pos, sizeof(report), "\nreason: ");
		pos = _raw_append(report, pos, sizeof(report), _signal_name(p_signal));
		pos = _raw_append(report, pos, sizeof(report), "\nsignal: ");
		pos = _raw_append_uint(report, pos, sizeof(report), (uint64_t)p_signal);
		pos = _raw_append(report, pos, sizeof(report), "\nfault_address: 0x");
		const uintptr_t address = p_info ? (uintptr_t)p_info->si_addr : 0;
		pos = _raw_append_hex(report, pos, sizeof(report), (uint64_t)address);
		pos = _raw_append(report, pos, sizeof(report), "\nstack: unavailable in async-signal-safe handler; see Android logcat/tombstone and log-tail.txt\n");
		const int fd = open(s.crash_file_path, O_WRONLY | O_CREAT | O_TRUNC, 0644);
		if (fd >= 0) {
			const char *cursor = report;
			size_t remaining = pos;
			while (remaining > 0) {
				const ssize_t written = write(fd, cursor, remaining);
				if (written <= 0) {
					break;
				}
				cursor += written;
				remaining -= (size_t)written;
			}
			close(fd);
		}
	}
	struct sigaction default_action;
	memset(&default_action, 0, sizeof(default_action));
	default_action.sa_handler = SIG_DFL;
	sigemptyset(&default_action.sa_mask);
	sigaction(p_signal, &default_action, nullptr);
	sigset_t unblock_mask;
	sigemptyset(&unblock_mask);
	sigaddset(&unblock_mask, p_signal);
	sigprocmask(SIG_UNBLOCK, &unblock_mask, nullptr);
	kill(getpid(), p_signal);
	_exit(128 + p_signal);
}

void _install_crash_handler_locked() {
	DiagnosticsState &s = _state();
	if (s.crash_handler_installed) {
		return;
	}
	struct sigaction action;
	memset(&action, 0, sizeof(action));
	action.sa_sigaction = _native_crash_handler;
	action.sa_flags = SA_SIGINFO;
	sigemptyset(&action.sa_mask);
	const int signals[] = { SIGSEGV, SIGABRT, SIGFPE, SIGILL, SIGBUS };
	for (int signal_number : signals) {
		sigaction(signal_number, &action, nullptr);
	}
	s.crash_handler_installed = true;
}
#endif

} // namespace

bool EditorDiagnostics::is_initialized() {
	MutexLock lock(_mutex());
	return _state().initialized;
}

String EditorDiagnostics::get_log_directory() {
	MutexLock lock(_mutex());
	return _state().root;
}

String EditorDiagnostics::get_current_report_directory() {
	MutexLock lock(_mutex());
	return _state().current_report_dir;
}

String EditorDiagnostics::get_session_id() {
	MutexLock lock(_mutex());
	return _state().session;
}

void EditorDiagnostics::journal(const String &p_event, const String &p_details) {
	MutexLock lock(_mutex());
	if (in_diagnostics) {
		return;
	}
	in_diagnostics = true;
	_journal_locked(p_event, p_details);
	in_diagnostics = false;
}

void EditorDiagnostics::initialize(const String &p_mode) {
	MutexLock lock(_mutex());
	DiagnosticsState &s = _state();
	if (s.initialized) {
		return;
	}
	in_diagnostics = true;

	s.shutting_down = false;
	s.mode = p_mode.is_empty() ? "editor" : p_mode;
	s.version = String(VERSION_FULL_BUILD);
	s.pid = OS::get_singleton()->get_process_id();
	s.start_ms = OS::get_singleton()->get_ticks_msec();
	s.journal_dropped = 0;
	s.journal_entries.clear();

	String root;
#ifdef ANDROID_ENABLED
	const String downloads = OS::get_singleton()->get_system_dir(OS::SYSTEM_DIR_DOWNLOADS, true);
	if (!downloads.is_empty()) {
		root = downloads.path_join("GodotEngineDiagnostics");
	}
#endif
	if (root.is_empty() || !_prepare_root(root)) {
		root = OS::get_singleton()->get_user_data_dir().path_join("diagnostics");
		if (!_prepare_root(root)) {
			in_diagnostics = false;
			return;
		}
	}

	s.root = root;
	s.log_path = s.root.path_join("editor.log");
	s.session = _utc_compact() + "-" + itos(s.pid);
	s.current_report_dir = s.root.path_join("reports").path_join(s.session);
	s.marker_path = s.root.path_join("sessions").path_join(itos(s.pid) + ".json");
	DirAccess::make_dir_recursive_absolute(s.current_report_dir);
	s.initialized = true;

	_sweep_stale_sessions_locked();
	_rotate_log_locked();
	_open_log_locked();
	_write_readme_locked();

	const String started = _utc_compact();
	_write_session_json_locked(s.current_report_dir, s.session, s.pid, started, s.mode, String(), String());
	_rewrite_journal_locked();
	const String marker = "{\n  \"pid\": " + itos(s.pid) + ",\n  \"session\": \"" + _json_escape(s.session) + "\",\n  \"started_utc\": \"" + _json_escape(started) + "\",\n  \"mode\": \"" + _json_escape(s.mode) + "\"\n}\n";
	_write_text_file_blocking(s.marker_path, marker);

#ifdef ANDROID_ENABLED
	_copy_raw(s.crash_file_path, sizeof(s.crash_file_path), s.current_report_dir.path_join("crash.txt"));
	_copy_raw(s.crash_tail_path, sizeof(s.crash_tail_path), s.current_report_dir.path_join("log-tail.txt"));
	_copy_raw(s.crash_log_path, sizeof(s.crash_log_path), s.log_path);
	_copy_raw(s.crash_session, sizeof(s.crash_session), s.session);
	_copy_raw(s.crash_mode, sizeof(s.crash_mode), s.mode);
	_copy_raw(s.crash_version, sizeof(s.crash_version), s.version);
	_install_crash_handler_locked();
#endif

	if (!s.logger_registered) {
		OS::get_singleton()->add_logger(new EditorDiagnosticsLogger());
		s.logger_registered = true;
	}

	if (!s.log_file.is_valid()) {
		s.initialized = false;
		in_diagnostics = false;
		OS::get_singleton()->printerr("Editor diagnostics: failed to open log file at %s\n", s.log_path.utf8().get_data());
		return;
	}

	_write_log_line_locked(vformat("GodotEngine diagnostics v1 | mode=%s version=%s pid=%d session=%s", s.mode, s.version, s.pid, s.session), false);
	_write_log_line_locked("Diagnostics folder: " + s.root, false);
	_journal_locked("engine.start", "mode=" + s.mode + " version=" + s.version + " pid=" + itos(s.pid));
	in_diagnostics = false;
}

void EditorDiagnostics::shutdown() {
	MutexLock lock(_mutex());
	DiagnosticsState &s = _state();
	if (!s.initialized) {
		return;
	}
	in_diagnostics = true;
	_write_log_line_locked("Editor diagnostics clean shutdown", false);
	s.shutting_down = true;
	if (s.log_file.is_valid()) {
		s.log_file->flush();
		s.log_file->close();
		s.log_file.unref();
	}
	_cleanup_current_report_locked();
	if (!s.marker_path.is_empty()) {
		DirAccess::remove_absolute(s.marker_path);
	}
	s.initialized = false;
	in_diagnostics = false;
}
