#pragma once

#include <atomic>
#include <cstddef>
#include <string>
#include <utility>

namespace exit_confirmation
{
	// Track the lifetime of the download, independent of queue slots. A long
	// postprocessor can release its slot while yt-dlp still owns the file.
	class download
	{
		std::atomic_size_t *count;
	public:
		explicit download(std::atomic_size_t &active) : count(&active) { ++active; }
		download(const download &) = delete;
		download(download &&other) noexcept : count(std::exchange(other.count, nullptr)) {}
		~download() { finish(); }
		void finish() noexcept
		{
			if(auto *active = std::exchange(count, nullptr)) --*active;
		}
	};

	struct activity
	{
		std::size_t downloads, recordings;
		bool busy() const { return downloads || recordings; }

		std::wstring question() const
		{
			std::wstring text;
			if(downloads) text += L"Active downloads: " + std::to_wstring(downloads) + L"\n";
			if(recordings) text += L"Live recordings: " + std::to_wstring(recordings) + L"\n";
			return text + L"\nStop all active transfers and exit?\nUnfinished files may remain on disk.";
		}
	};

	// The native dialog runs a nested message loop. A second close request
	// must not reach shutdown even if the last transfer has just finished.
	class prompt
	{
		bool showing = false;
	public:
		template<class Ask>
		bool confirm(Ask ask)
		{
			if(showing) return false;
			showing = true;
			const bool yes = ask();
			showing = false;
			return yes;
		}

		template<class Ask>
		bool allow(activity current, Ask ask)
		{
			if(!current.busy()) return !showing;
			return confirm([&] { return ask(current.question()); });
		}
	};
}
