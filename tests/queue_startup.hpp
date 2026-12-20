#pragma once
#include "../ytdlp-interface/queue_startup.hpp"
#include <cassert>
#include <iostream>
#include <thread>

inline void test_startup(const std::filesystem::path &root)
{
	using namespace queue_storage;
	const store cache {root / "unfinished_qitems"};
	const auto legacy = root / "unfinished_qitems_data.json";
	startup_reader::index_type index {{"", {}}, {"group", {}}};
	for(int n = 0; n < 130; ++n)
	{
		auto url = "item-" + std::to_string(n);
		index[n / 65].second.push_back(url);
		if(n != 3 && n != 9)
			assert(cache.save_data(url, {{"vidinfo", {{"id", n}}}, {"output_buffer", std::string(12000, 'x')}}));
	}
	index[1].second.push_back("item-0");
	assert(cache.mark_done("item-9"));
	assert(write_json(legacy, {{"item-3", {{"vidinfo", {{"id", 3}}}}}}));
	const history actions {root / "queue_history"};
	assert(actions.record("remove", json::array({{{"url", "removed"}, {"columns", {"site", "title"}}}})));
	for(bool keep : {true, false})
	{
		startup_reader reader;
		std::map<std::string, std::string> titles {{"item-45", "saved title"}};
		reader.start(legacy, index, titles, keep);
		size_t count = 0, batches = 0;
		const auto end = std::chrono::steady_clock::now() + std::chrono::seconds(30);
		do
		{
			const auto n = reader.drain([&](startup_reader::row row)
			{
				if(!keep && (count == 9 || count == 45)) ++count;
				assert(row.url == "item-" + std::to_string(count));
				assert(row.category == count / 65);
				assert(row.completed == (count == 9 || count == 45));
				if(count == 9) assert(row.data.is_null());
				else assert(row.data.at("vidinfo").at("id") == count);
				++count;
			});
			assert(n <= 16);
			if(n) ++batches;
			else std::this_thread::sleep_for(std::chrono::milliseconds(1));
			assert(std::chrono::steady_clock::now() < end);
		} while(!reader.finish());
		assert(count == 130 && batches >= 8);
		assert(reader.omitted == !keep && !reader.write_failed);
		assert(cache.is_done("item-9") && !fs::exists(legacy) && cache.has_data("item-3"));
		assert(reader.preview[0].available && reader.preview[0].titles.at(0).second == "title");
		assert(!reader.preview[1].available);
		std::cout << "Startup reader: " << (keep ? 130 : 128) << " rows, " << batches << " batches\n";
	}
	{
		startup_reader cancelled;
		cancelled.start(legacy, index, {}, false);
		cancelled.cancel();
	}
	assert(cache.is_done("item-9") && cache.has_data("item-129"));
}
