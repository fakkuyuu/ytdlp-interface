#include "../ytdlp-interface/queue_storage.hpp"
#include <cassert>
#include <chrono>

int main(int argc, char **argv)
{
	using namespace queue_storage;
	assert(argc == 2);
	const fs::path root {argv[1]};
	fs::create_directories(root);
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
}
