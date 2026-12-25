#pragma once
#ifdef _WIN32
#include "queue_startup.hpp"
#include "live_arguments_fixture.hpp"
#pragma comment(lib, "user32.lib")

// Run a disposable copy of the built GUI on the Windows CI runner. All URLs
// are synthetic, cached and offline. No yt-dlp, browser or real settings.
inline void test_startup_windows(const std::filesystem::path &root, bool retain = false)
{
	using namespace queue_storage;
	if(!GetEnvironmentVariableW(L"GITHUB_ACTIONS", nullptr, 0)) return;
	fs::create_directories(root);
	const auto app = fs::absolute(root / "queue-smoke.exe");
	for(auto &f : fs::recursive_directory_iterator("ytdlp-interface"))
		if(f.path().filename() == "ytdlp-interface.exe" && f.path().parent_path().filename() == "Release")
			fs::copy_file(f.path(), app, fs::copy_options::overwrite_existing);
	assert(fs::exists(app));
	const auto settings = root / "ytdlp-interface.json";
	const store cache {root / "unfinished_qitems"};
	auto urls = json::array();
	const std::string emoji = "Sample\xf0\x9f\x99\x8c";
	const std::string uncached = "Music \xf0\x9f\x8e\xb6 + \xf0\x9f\x94\xa5";
	for(int n = 0; n < 130; ++n)
	{
		const auto url = "https://localhost/media/" + std::to_string(n);
		urls.push_back(url);
		const auto title = retain && n == 42 ? emoji : "Test " + std::to_string(n);
		assert(cache.save_data(url, {
			{"columns", {{"website", "localhost"}, {"status", n == 12 ? "skip" : "queued"}, {"title", title}}},
			{"media_title", title}, {"vidinfo", {{"id", n}, {"description", std::string(131072, 'x')},
				{"live_status", n == 13 ? "post_live" : "was_live"}, {"availability", n == 14 ? "private" : "public"}}}
		}));
	}
	// Removing this extra marker triggers a settings save at the end of restoration.
	const std::string sentinel = "https://localhost/completed";
	assert(cache.mark_done(sentinel));
	auto input = urls;
	input.push_back(sentinel);
	json cfg = {{"ytdlp_path",""}, {"outpath","."}, {"fmt1",""}, {"fmt2",""}, {"ratelim",0},
		{"ratelim_unit",0}, {"output_template","%(title)s.%(ext)s"}, {"max_concurrent_downloads",1},
		{"cb_lengthyproc",false}, {"max_proc_dur",1000}, {"common_dl_options",true},
		{"cb_autostart",false}, {"cb_queue_autostart",false}, {"unfinished_queue_items",input}};
	// r32 column order and widths, plus a newer check than the cached metadata.
	cfg["queue_columns"] = {{"order", json::array({0,1,9,2,10,3,5,6,7,8,4,11})},
		{"widths", json::array({30,40,280,110,90,105,145,50,100,180,120,150})}};
	cfg["queue_archives"][urls.at(15).get<std::string>()] = "Members only";
	if(retain)
	{
		// One title comes from a real cached row and one from the saved index.
		// A successful exit must write the first title into the index as well.
		assert(cache.mark_done(urls.at(42).get<std::string>()));
		cfg["cb_keep_done"] = true;
		cfg["completed_queue_titles"][sentinel] = uncached;
	}
	const auto &expected = retain ? input : urls;
	for(bool early : {true, false})
	{
		if(retain && early) continue;
		if(!early)
		{
			// Run the actual watcher with the local fake child. No network.
			const auto fake = fs::absolute("fork-update-test.exe");
			assert(fs::exists(fake));
			fs::copy_file(fake, root / "yt-dlp.exe", fs::copy_options::overwrite_existing);
			const json watch = {
				{"channels", json::array({json{{"url","https://www.youtube.com/@offline-fixture"},{"enabled",true}}})},
				{"interval", 60}, {"folder", "Live test"}, {"from_start", true},
				{"custom", {{"enabled", true}, {"skip_sleep", true}, {"text", live_test_options}}}
			};
			assert(write_json(root / "live-watch.json", watch));
		}
		assert(write_json(settings, cfg));
		STARTUPINFOW si {};
		si.cb = sizeof(si);
		PROCESS_INFORMATION pi {};
		const auto begin = GetTickCount64();
		assert(CreateProcessW(app.c_str(), nullptr, nullptr, nullptr, FALSE, 0, nullptr, app.parent_path().c_str(), &si, &pi));
		CloseHandle(pi.hThread);
		struct window_info { DWORD pid; HWND hwnd; } window {pi.dwProcessId, nullptr};
		ULONGLONG slowest = 0;
		unsigned probes = 0;
		bool complete = false;
		while(GetTickCount64() - begin < 30000 && WaitForSingleObject(pi.hProcess, 10) == WAIT_TIMEOUT)
		{
			if(!window.hwnd)
				EnumWindows([](HWND w, LPARAM param) -> BOOL {
					auto &info = *reinterpret_cast<window_info *>(param);
					DWORD pid = 0;
					GetWindowThreadProcessId(w, &pid);
					if(pid != info.pid) return TRUE;
					wchar_t name[256] {};
					GetWindowTextW(w, name, 256);
					if(!std::wstring_view(name).starts_with(L"ytdlp-interface v")) return TRUE;
					info.hwnd = w;
					return FALSE;
				}, reinterpret_cast<LPARAM>(&window));
			if(!window.hwnd) continue;
			const auto before = GetTickCount64();
			DWORD_PTR result {};
			assert(SendMessageTimeoutW(window.hwnd, WM_NULL, 0, 0, SMTO_ABORTIFHUNG | SMTO_BLOCK, 3000, &result));
			auto elapsed = GetTickCount64() - before;
			if(elapsed > slowest) slowest = elapsed;
			++probes;
			const auto current = read_json(settings);
			complete = current.contains("unfinished_queue_items") && current.at("unfinished_queue_items") == expected;
			if(early ? probes >= 3 : complete && fs::exists(root / "live-saved.json") &&
				read_json(root / "live-history.json").dump().find("\"Saved\"") != std::string::npos) break;
		}
		std::cout << "Windows GUI startup: early=" << early << ", complete=" << complete <<
			", elapsed_ms=" << GetTickCount64()-begin << ", probes=" << probes << ", max_WM_NULL_ms=" << slowest << std::endl;
		assert(window.hwnd && probes && (early || complete));
		if(!early)
		{
			assert(read_json(root / "live-saved.json") == json::array({"0123456789_"}));
			const auto records = read_json(root / "live-history.json");
			assert(records.size() == 1 && records[0].at("id") == "0123456789_");
			assert(records[0].at("channel") == "Test channel" && records[0].at("title") == "A test stream");
			assert(records[0].at("file") == "D:\\Custom path\\test.mkv" && !records[0].at("started").empty());
			// Open the actual history tab and close it without adding any rows.
			assert(PostMessageW(window.hwnd, WM_KEYDOWN, VK_F8, 1));
			window_info dialog {pi.dwProcessId, nullptr};
			const auto start_history = GetTickCount64();
			while(GetTickCount64() - start_history < 10000 && !dialog.hwnd)
			{
				Sleep(50);
				EnumWindows([](HWND w, LPARAM param) -> BOOL {
					auto &info = *reinterpret_cast<window_info *>(param);
					DWORD pid = 0;
					GetWindowThreadProcessId(w, &pid);
					if(pid != info.pid || !IsWindowVisible(w)) return TRUE;
					wchar_t name[128] {};
					GetWindowTextW(w, name, 128);
					if(std::wstring_view(name) != L"Live watch - YouTube") return TRUE;
					info.hwnd = w;
					return FALSE;
				}, reinterpret_cast<LPARAM>(&dialog));
			}
			assert(dialog.hwnd && PostMessageW(dialog.hwnd, WM_CLOSE, 0, 0));
			for(unsigned n = 0; n < 150 && IsWindow(dialog.hwnd); ++n) Sleep(50);
			assert(!IsWindow(dialog.hwnd) && IsWindow(window.hwnd));
			std::cout << "Recording history: one saved row, actual path, F8 dialog, unchanged queue OK" << std::endl;
			std::cout << "Live watch: clean probe, custom arguments, skip sleep, from-start fallback and saved ID OK" << std::endl;
		}
		assert(PostMessageW(window.hwnd, WM_CLOSE, 0, 0));
		assert(WaitForSingleObject(pi.hProcess, 30000) == WAIT_OBJECT_0);
		DWORD exit_code = 0;
		assert(GetExitCodeProcess(pi.hProcess, &exit_code) && exit_code == 0);
		CloseHandle(pi.hProcess);
		const auto saved = read_json(settings);
		assert(saved.at("unfinished_queue_items") == expected || (early && saved.at("unfinished_queue_items") == input));
		if(retain)
		{
			const auto &archives = saved.at("queue_archives");
			assert(archives.at(urls.at(13).get<std::string>()) == "post_live");
			assert(archives.at(urls.at(14).get<std::string>()) == "Private");
			assert(archives.at(urls.at(15).get<std::string>()) == "Members only");
			const auto &layout = saved.at("queue_columns");
			assert(layout.at("archive") == true && layout.at("order") == json::array({0,1,9,2,10,3,12,5,6,7,8,4,11}));
			std::cout << "Windows GUI: archive states, saved override and r32 column migration OK" << std::endl;
			const auto &titles = saved.at("completed_queue_titles");
			assert(saved.at("cb_keep_done") == true && titles.size() == 2);
			assert(titles.at(urls.at(42).get<std::string>()) == emoji && titles.at(sentinel) == uncached);
			std::cout << "Windows GUI: 131 rows retained with cached and uncached emoji completion titles" << std::endl;
		}
		assert(cache.read_data(urls.at(12).get<std::string>()).at("columns").at("status") == "skip");
		assert(cache.read_data(urls.at(129).get<std::string>()).at("vidinfo").at("id") == 129);
	}
}
#endif

#ifdef _WIN32
inline void test_local_windows(const std::filesystem::path &root, const std::filesystem::path &built)
{
	using namespace queue_storage;
	if(!GetEnvironmentVariableW(L"GITHUB_ACTIONS", nullptr, 0)) return;
	fs::create_directories(root);
	const auto app = fs::absolute(root / "local-smoke.exe");
	fs::copy_file(built, app, fs::copy_options::overwrite_existing);
	fs::copy_file("fork-update-test.exe", root / "ffmpeg.exe", fs::copy_options::overwrite_existing);
	const auto one = fs::absolute(root / "first clip.ts"), two = fs::absolute(root / "second.mkv");
	std::ofstream(one) << "first";
	std::ofstream(two) << "second";
	std::ofstream(root / "first clip.encoded.mp4") << "existing";
	const auto settings = root / "ytdlp-interface.json";
	json cfg = {{"ytdlp_path",""}, {"outpath",fs::absolute(root).string()}, {"fmt1",""}, {"fmt2",""}, {"ratelim",0},
		{"ratelim_unit",0}, {"output_template","%(title)s.%(ext)s"}, {"max_concurrent_downloads",4},
		{"cb_lengthyproc",false}, {"max_proc_dur",1000}, {"common_dl_options",true},
		{"cb_autostart",false}, {"cb_queue_autostart",true}, {"cb_keep_done",true},
		{"unfinished_queue_items",json::array({one.string(), two.string()})}};
	assert(write_json(settings, cfg));
	STARTUPINFOW si {};
	si.cb = sizeof(si);
	PROCESS_INFORMATION pi {};
	assert(CreateProcessW(app.c_str(), nullptr, nullptr, nullptr, FALSE, 0, nullptr, app.parent_path().c_str(), &si, &pi));
	CloseHandle(pi.hThread);
	struct window_info { DWORD pid; HWND hwnd; } window {pi.dwProcessId, nullptr};
	for(int n=0; n<300; ++n)
	{
		Sleep(100);
		if(!window.hwnd) EnumWindows([](HWND w, LPARAM param) -> BOOL {
			auto &info = *reinterpret_cast<window_info *>(param);
			DWORD pid = 0;
			GetWindowThreadProcessId(w,&pid);
			if(pid != info.pid) return TRUE;
			wchar_t name[256] {};
			GetWindowTextW(w,name,256);
			if(!std::wstring_view(name).starts_with(L"ytdlp-interface v")) return TRUE;
			info.hwnd = w;
			return FALSE;
		}, reinterpret_cast<LPARAM>(&window));
		if(window.hwnd && fs::exists(root / "second.encoded.mp4") &&
			fs::exists(root / "first clip.encoded (2).mp4")) break;
	}
	for(const auto &f : fs::directory_iterator(root))
		std::cout << "Local GUI fixture: " << f.path().filename().string() << std::endl;
	assert(window.hwnd && PostMessageW(window.hwnd, WM_CLOSE, 0, 0));
	assert(WaitForSingleObject(pi.hProcess, 15000) == WAIT_OBJECT_0);
	DWORD code = 0;
	assert(GetExitCodeProcess(pi.hProcess,&code) && code == 0);
	CloseHandle(pi.hProcess);
	assert(fs::file_size(one) == 5 && fs::file_size(two) == 6);
	assert(fs::file_size(root / "first clip.encoded.mp4") == 8);
	assert(fs::file_size(root / "first clip.encoded (2).mp4") == 7 && fs::file_size(root / "second.encoded.mp4") == 7);
	assert(!fs::exists(root / "encoding.busy") && !fs::exists(root / ".ytdlp-encode-0"));
	assert(read_json(settings).at("completed_queue_titles").size() == 2);
	std::cout << "Windows GUI: two local encodes, serial queue, collision and retention OK" << std::endl;
}
#endif
