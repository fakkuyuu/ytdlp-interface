#pragma once
#include "live_watch.hpp"
#include <windows.h>
#include <mutex>
#include <filesystem>

namespace live_watch
{
	inline std::wstring wide(const std::string &s)
	{
		const auto length = MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS, s.c_str(), -1, nullptr, 0);
		if(!length || s.find('\0') != s.npos) throw std::invalid_argument("Invalid UTF-8");
		std::wstring out(length, L'\0');
		MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS, s.c_str(), -1, out.data(), length);
		out.pop_back();
		return out;
	}

	inline std::wstring command_line(const std::vector<std::string> &args)
	{
		std::wstring cmd;
		for(auto &a : args)
		{
			if(!cmd.empty()) cmd += L' ';
			cmd += L'"';
			size_t backslashes = 0;
			for(auto c : wide(a))
			{
				if(c == L'\\') { ++backslashes; continue; }
				cmd.append(c == L'"' ? 2 * backslashes + 1 : backslashes, L'\\');
				cmd += c;
				backslashes = 0;
			}
			cmd.append(2 * backslashes, L'\\');
			cmd += L'"';
		}
		return cmd;
	}

	struct handle
	{
		HANDLE value = nullptr;
		handle() = default;
		handle(const handle &) = delete;
		handle &operator=(const handle &) = delete;
		void reset() { if(value && value != INVALID_HANDLE_VALUE) CloseHandle(value); value = nullptr; }
		~handle() { reset(); }
	};

	inline void interrupt(DWORD pid)
	{
		// Each child has a private hidden console. Never broadcast to the
		// interface's own terminal, or to a different download's console.
		static std::mutex console;
		std::lock_guard lock(console);
		if(!AttachConsole(pid)) return;
		SetConsoleCtrlHandler(nullptr, TRUE);
		GenerateConsoleCtrlEvent(CTRL_C_EVENT, 0);
		FreeConsole();
	}

	inline result run(const request &req, const std::vector<std::string> &args, const token &state)
	{
		result out;
		auto failure = [&](std::string reason) {
			out.error = std::move(reason);
			return out;
		};
		if(args.empty() || args.front().empty()) return failure("Select yt-dlp.exe in Settings");
		auto cmd = command_line(args);
		handle reader, writer, input, tree, process, thread;
		SECURITY_ATTRIBUTES sa {sizeof(sa), nullptr, TRUE};
		if(!CreatePipe(&reader.value, &writer.value, &sa, 0) ||
			!SetHandleInformation(reader.value, HANDLE_FLAG_INHERIT, 0)) return failure("Cannot create output pipe");
		input.value = CreateFileW(L"NUL", GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE, &sa, OPEN_EXISTING, 0, nullptr);
		if(input.value == INVALID_HANDLE_VALUE) return failure("Cannot open input handle");
		tree.value = CreateJobObjectW(nullptr, nullptr);
		JOBOBJECT_EXTENDED_LIMIT_INFORMATION limits {};
		limits.BasicLimitInformation.LimitFlags = JOB_OBJECT_LIMIT_KILL_ON_JOB_CLOSE;
		if(!tree.value || !SetInformationJobObject(tree.value, JobObjectExtendedLimitInformation, &limits, sizeof(limits)))
			return failure("Cannot prepare child job");
		STARTUPINFOEXW si {};
		si.StartupInfo.cb = sizeof(si);
		si.StartupInfo.dwFlags = STARTF_USESHOWWINDOW | STARTF_USESTDHANDLES;
		si.StartupInfo.wShowWindow = SW_HIDE;
		si.StartupInfo.hStdInput = input.value;
		si.StartupInfo.hStdOutput = si.StartupInfo.hStdError = writer.value;
		SIZE_T bytes = 0;
		InitializeProcThreadAttributeList(nullptr, 1, 0, &bytes);
		std::vector<unsigned char> storage(bytes);
		si.lpAttributeList = reinterpret_cast<LPPROC_THREAD_ATTRIBUTE_LIST>(storage.data());
		if(!InitializeProcThreadAttributeList(si.lpAttributeList, 1, 0, &bytes))
			return failure("Cannot initialize child handles");
		HANDLE handles[] = {input.value, writer.value};
		PROCESS_INFORMATION pi {};
		auto exe = wide(args.front());
		const bool created = UpdateProcThreadAttribute(si.lpAttributeList, 0, PROC_THREAD_ATTRIBUTE_HANDLE_LIST,
			handles, sizeof(handles), nullptr, nullptr) && !state->stop &&
			CreateProcessW(exe.c_str(), cmd.data(), nullptr, nullptr, TRUE,
				CREATE_NEW_CONSOLE | CREATE_SUSPENDED | EXTENDED_STARTUPINFO_PRESENT,
				nullptr, nullptr, &si.StartupInfo, &pi);
		auto code = GetLastError();
		DeleteProcThreadAttributeList(si.lpAttributeList);
		if(!created) return failure("Cannot launch yt-dlp (Windows " + std::to_string(code) + ")");
		process.value = pi.hProcess;
		thread.value = pi.hThread;
		writer.reset();
		input.reset();
		if(!AssignProcessToJobObject(tree.value, pi.hProcess) || ResumeThread(pi.hThread) == DWORD(-1))
		{
			TerminateProcess(pi.hProcess, 1);
			return failure("Cannot start child job");
		}
		thread.reset();
		std::string line;
		auto consume = [&] {
			if(line.empty()) return;
			if(!req.scan()) out.trace.observe(line, state->opened, out.saved);
			if(line.starts_with("ERROR:"))
			{
				out.error = line.substr(0, 512);
				// A byte cap can cut a multibyte error message in the middle.
				try { (void)json(out.error).dump(); }
				catch(const json::exception &) { out.error = "ERROR: Invalid UTF-8 in yt-dlp output"; }
			}
			else if(req.archive())
			{
				if(line.starts_with("LW_ARCHIVE:") && line.size() <= 128) out.archive_line = line;
				if(line.find("live_status=post_live") != line.npos) out.processing = true;
			}
			else if(req.scan() && line.front() == '{') out.parse_entry(line);
			else if(!req.scan())
			{
				if(line == "LW_OPEN:" + req.video.id) state->opened = true;
				if(line == "LW_SAVED:" + req.video.id) out.saved = true;
				if(line.starts_with("LW_") || req.chat()) out.parse_output(line);
				if(line.starts_with("LW_BYTES:"))
				{
					uint64_t count = 0;
					std::from_chars(line.data() + 9, line.data() + line.size(), count);
					if(count > 0) { state->bytes = count; state->opened = true; }
				}
			}
			line.clear();
		};
		auto start = clock_type::now();
		std::optional<instant> stopping;
		for(;;)
		{
			const auto wait = WaitForSingleObject(pi.hProcess, 80);
			if(wait == WAIT_FAILED) return failure("Process wait failed");
			for(int chunk = 0; chunk < 128; ++chunk)
			{
				DWORD available = 0, used = 0;
				char buf[8192];
				if(!PeekNamedPipe(reader.value, nullptr, 0, nullptr, &available, nullptr) || !available ||
					!ReadFile(reader.value, buf, sizeof(buf), &used, nullptr) || !used) break;
				for(DWORD i = 0; i < used; ++i)
				{
					if(buf[i] == '\n' || buf[i] == '\r') consume();
					else if(line.size() < 2097152) line += buf[i];
				}
			}
			if(wait == WAIT_OBJECT_0)
			{
				consume();
				DWORD exit_code = 1;
				if(GetExitCodeProcess(pi.hProcess, &exit_code)) out.trace.exit_code = exit_code;
				out.ok = !stopping && !state->stop && exit_code == 0;
				if(!out.ok && out.error.empty()) out.error = "yt-dlp exit " + std::to_string(exit_code);
				if(!req.scan()) out.inspect_file(req.chat(), req.chat() && out.ok);
				return out;
			}
			auto now = clock_type::now();
			const bool timeout = !req.chat() && now - start > seconds(req.scan() ? 45 : 90) && !state->opened;
			if(!stopping && (state->stop || timeout))
			{
				if(req.scan()) return failure("Check timed out");
				stopping = now;
				out.error = timeout ? "Recording startup timed out" : "Stopped";
				interrupt(pi.dwProcessId);
			}
			if(stopping && now - *stopping > seconds(req.chat() ? 30 : 8))
			{
				if(req.chat())
				{
					// Do not let an unresponsive chat process hold shutdown open.
					// Wait for termination before inspecting or renaming its .part file.
					TerminateProcess(pi.hProcess, ERROR_CANCELLED);
					WaitForSingleObject(pi.hProcess, 2000);
					out.error = "Chat process did not stop cleanly; remaining chat fragments were kept for recovery";
					out.inspect_file(true);
				}
				return out;
			}
		}
	}
}
