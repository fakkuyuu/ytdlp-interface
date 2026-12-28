#include "queue_startup.hpp"
#include "../ytdlp-interface/queue_download.hpp"
#include <future>
#include "queue_startup_windows.hpp"
#include "../ytdlp-interface/output_view.hpp"
#include "../ytdlp-interface/queue_history.hpp"
#include <cassert>
#include <chrono>

int main(int argc, char **argv)
{
	using namespace queue_storage;
	assert(argc == 2);
	const fs::path root {argv[1]};
	fs::create_directories(root);
	{
		using output_view::download_directory;
		const auto path = root / fs::path(u8"Folder with spaces \u52d5\u753b");
		const auto file = path / "sample.mp4";
		fs::create_directories(path);
		std::ofstream(file) << "fixture";
		assert(download_directory({}).empty());
		assert(download_directory(file).empty());
		assert(download_directory(path / "missing").empty() && !fs::exists(path / "missing"));
		assert(fs::equivalent(download_directory(fs::absolute(path)), path));
		assert(fs::equivalent(download_directory(fs::relative(path)), path));
		assert(fs::equivalent(download_directory("."), fs::current_path()));
		assert(fs::equivalent(download_directory(fs::absolute(root).root_path()), fs::absolute(root).root_path()));
		std::cout << "Download folder: relative, absolute, root, spaces, Unicode, missing and regular file OK" << std::endl;
	}
	test_startup(root / "startup");
#ifdef _WIN32
	{
		std::promise<void> finish;
		std::thread worker([gate = finish.get_future()] { gate.wait(); });
		assert(!queue_download::reap(worker) && worker.joinable());
		finish.set_value();
		assert(WaitForSingleObject(worker.native_handle(), 5000) == WAIT_OBJECT_0);
		assert(queue_download::reap(worker) && !worker.joinable());
		assert(queue_download::reap(worker));
	}
	test_startup_windows(root / "windows");
	test_startup_windows(root / "retained", true);
	test_local_windows(root / "local", root / "windows" / "queue-smoke.exe");
#endif
	const auto settings = root / "settings.json";
	const json config = {{"unfinished_queue_items", {"url"}}};
	assert(write_json(settings, config, 4));
	const auto old = fs::last_write_time(settings) - std::chrono::hours(24);
	fs::last_write_time(settings, old);
	const auto stamp = fs::last_write_time(settings);
	// A directory in the temp file's place also detects attempts to open it.
	fs::create_directory(root / "settings.json.tmp");
	assert(write_json(settings, config, 4));
	assert(fs::last_write_time(settings) == stamp);
	assert(!write_json(settings, json::object(), 4));
	assert(read_json(settings) == config);
	fs::remove(root / "settings.json.tmp");
	assert(write_json(settings, json::object(), 4));
	assert(read_json(settings) == json::object());

	const store cache {root};
	const std::string url = "url";
	const auto path = root / (key(url) + ".json");
	const json metadata = {{"title", std::string(20000, 'x') + char(0xa0)}};
	assert(cache.save_data(url, metadata));
	fs::last_write_time(path, stamp);
	assert(cache.save_data(url, metadata));
	assert(fs::last_write_time(path) == stamp);
	// Same length and timestamp, different bytes near the end.
	std::fstream file {path, std::ios::in | std::ios::out | std::ios::binary};
	file.seekp(-2, std::ios::end);
	file.put('!');
	file.close();
	fs::last_write_time(path, stamp);
	assert(cache.save_data(url, metadata));
	assert(cache.read_data(url) == metadata);
	fs::remove(path);
	assert(cache.save_data(url, metadata));
	assert(cache.read_data(url) == metadata);
	assert(!save_row("done", false) && save_row("done", true));
	for(auto status : {"queued", "skip", "error", "stopped", "downloading"})
		assert(save_row(status, false) && save_row(status, true));
	for(bool keep : {false, true})
		assert(startup_row(keep, false, false) == startup_action::restore);
	assert(cache.mark_done(url));
	for(bool keep : {false, true})
	{
		const auto expected = keep ? startup_action::restore_done : startup_action::omit;
		assert(startup_row(keep, false, cache.is_done(url)) == expected);
		assert(startup_row(keep, true, cache.is_done(url)) == expected);
		assert(startup_row(keep, true, false) == expected);
	}
	auto files = cache.startup_files();
	assert(files && files->contains(key(url) + ".json") && files->contains(key(url) + ".done"));
	assert(!store{root / "missing"}.startup_files());
	assert(cache.backup_removed("category", {}));
	const std::string removed_url = "removed";
	assert(cache.save_data(removed_url, metadata));
	assert(cache.backup_removed("category", {removed_url}));
	assert(cache.save_data("orphan", metadata));
	cache.prune({key(url)}, true);
	assert(cache.read_data(removed_url) == metadata && cache.read_data(url) == metadata && cache.is_done(url));
	assert(!cache.has_data("orphan"));

#ifdef _WIN32
	// Exercise the actual add-history transaction while Windows denies replacement.
	const auto history_dir = root / "queue_history";
	const history undo{history_dir};
	const json entries = json::array({{{"url", "https://example.invalid/live"}}});
	assert(undo.record("First", entries, true));
	const auto index = history_dir / "index.json";
	HANDLE reader = CreateFileW(index.c_str(), GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE,
		nullptr, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr);
	assert(reader != INVALID_HANDLE_VALUE);
	auto tmp = index;
	tmp += ".tmp";
	std::thread release([&] {
		const auto timeout = std::chrono::steady_clock::now() + std::chrono::seconds(5);
		while(!fs::exists(tmp) && std::chrono::steady_clock::now() < timeout)
			std::this_thread::sleep_for(std::chrono::milliseconds(1));
		std::this_thread::sleep_for(std::chrono::milliseconds(60));
		CloseHandle(reader);
	});
	bool saved = undo.record("Add URL", entries, true);
	release.join();
	assert(saved && undo.index().at("undo").size() == 2);

	const auto previous = undo.index();
	assert(SetFileAttributesW(index.c_str(), FILE_ATTRIBUTE_READONLY));
	assert(!undo.record("Denied", entries, true));
	assert(undo.index() == previous && !fs::exists(tmp));
	assert(SetFileAttributesW(index.c_str(), FILE_ATTRIBUTE_NORMAL));
	assert(undo.record("Retry", entries, true));
	assert(undo.index().at("undo").size() == 3);
#endif
}
