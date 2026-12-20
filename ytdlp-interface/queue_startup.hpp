#pragma once

#include "queue_history.hpp"
#include <atomic>
#include <chrono>
#include <deque>
#include <future>
#include <map>

namespace queue_storage
{
	// Only the UI owns widgets and gui_bottoms. This reader owns a snapshot of the
	// saved index and hands off parsed records in the original category/row order.
	class startup_reader
	{
	public:
		using index_type = std::vector<std::pair<std::string, std::vector<std::string>>>;
		struct row
		{
			size_t category;
			std::string url;
			bool completed;
			json data;
		};

	private:
		std::mutex mutex;
		std::deque<row> ready;
		std::atomic_bool stopping {false};
		std::future<void> task;

		void read(const fs::path &legacy_path, const index_type &index,
			const std::map<std::string, std::string> &completed, bool keep_done)
		{
			const store cache {legacy_path.parent_path() / "unfinished_qitems"};
			auto legacy = read_json(legacy_path);
			bool migrated = legacy.is_object();
			const auto files = cache.startup_files();
			std::unordered_set<std::string> seen, keep;
			for(size_t c = 0; c < index.size(); ++c)
			{
				for(const auto &url : index[c].second)
				{
					if(stopping) return;
					if(url.empty() || !seen.insert(url).second) continue;
					const auto k = key(url);
					// Retain even omitted markers until a subsequent launch sees the
					// new index. Closing during restoration must never lose a marker.
					keep.insert(k);
					const bool saved = completed.contains(url);
					const bool marked = !saved && (!files || files->contains(k + ".done")) && cache.is_done(url);
					const auto action = startup_row(keep_done, saved, marked);
					if(action == startup_action::omit)
					{
						omitted = true;
						continue;
					}
					json data;
					if(files ? files->contains(k + ".json") : cache.has_data(url))
						data = cache.read_data(url);
					else if(legacy.contains(url))
					{
						data = std::move(legacy.at(url));
						if(!cache.save_data(url, data))
						{
							migrated = false;
							write_failed = true;
						}
					}
					std::lock_guard lock {mutex};
					ready.push_back({c, url, action == startup_action::restore_done, std::move(data)});
				}
			}
			if(stopping) return;
			if(migrated)
			{
				std::error_code ec;
				fs::remove(legacy_path, ec);
			}
			cache.prune(keep, true);
			if(!stopping) preview = history{legacy_path.parent_path() / "queue_history"}.preview();
		}

	public:
		// These results are only consumed after finish() has synchronized with read().
		bool omitted {false}, write_failed {false};
		history::preview_type preview;

		void start(fs::path path, index_type index, std::map<std::string, std::string> done, bool keep_done)
		{
			task = std::async(std::launch::async, [this, path = std::move(path), index = std::move(index),
				done = std::move(done), keep_done] { read(path, index, done, keep_done); });
		}

		// Never wait on disk, parsing or another window message from the UI thread.
		template<class Apply>
		size_t drain(Apply apply)
		{
			using clock = std::chrono::steady_clock;
			const auto deadline = clock::now() + std::chrono::milliseconds(6);
			size_t count = 0;
			do
			{
				row next;
				{
					std::lock_guard lock {mutex};
					if(ready.empty()) break;
					next = std::move(ready.front());
					ready.pop_front();
				}
				apply(std::move(next));
				++count;
			}
			while(count < 16 && clock::now() < deadline);
			return count;
		}

		bool finish()
		{
			if(task.wait_for(std::chrono::seconds(0)) != std::future_status::ready) return false;
			// Check after the producer is done, including its very last push.
			if(!ready.empty()) return false;
			task.get();
			return true;
		}

		void cancel() { stopping = true; }
		~startup_reader()
		{
			cancel();
			if(task.valid()) task.wait();
		}
	};
}
