#pragma once
#include <algorithm>
#include <filesystem>
#include <string>
#include <string_view>

namespace output_view
{
	// Both views share the same bottom panel, even while options are collapsed.
	inline constexpr char layout[] = R"(vert margin=20 <Top> <weight=20>
			<Bottom weight=325 vert
				<prog weight=30>
				<weight=20 <> <l_preset weight=200> <weight=10> <expcol weight=20>>
				<gpopt weight=220> <gpopt_spacer weight=20>
				<weight=35 <> <btn_ytfmtlist weight=190> <ytfmt_spacer weight=20> <btncopy weight=328> <btncopy_spacer weight=20>
					<btnq weight=180> <weight=20> <btndl weight=200> <>>
			>
		)";

	inline constexpr char options_layout[] = R"(vert margin=20
			<weight=25 <l_out weight=122> <weight=15> <l_outpath> <weight=8> <open_folder weight=76>> <weight=20>
			<weight=25
				<l_rate weight=144> <weight=15> <tbrate weight=45> <weight=15> <com_rate weight=55>
				<> <cbtime weight=304> <> <cbsubs weight=140>
			> <weight=20>
			<weight=25 <l_chap weight=67> <weight=10> <com_chap weight=65> <> <cbkeyframes weight=194> <> <cbthumb weight=152> <> <cbmp3 weight=181> <> <cb_live_chat weight=165>>
			<weight=20> <weight=24 <cbargs weight=164> <weight=15> <com_args> <weight=10> <btnlabel weight=24> <weight=10> <btnerase weight=24>>
		)";

	// Relative paths follow the application's working directory, as for yt-dlp.
	// Never pass a regular file or an empty setting to the shell.
	inline std::filesystem::path download_directory(const std::filesystem::path &configured)
	{
		if(configured.empty()) return {};
		std::error_code ec;
		auto folder = std::filesystem::absolute(configured, ec);
		if(ec || !std::filesystem::is_directory(folder, ec)) return {};
		return folder;
	}

	// A byte limit must not leave the visible buffer starting in the middle
	// of a UTF-8 character, even after a large burst of FFmpeg diagnostics.
	inline size_t boundary(std::string_view s, size_t offset)
	{
		while(offset < s.size() && (static_cast<unsigned char>(s[offset]) & 0xc0) == 0x80) ++offset;
		return offset;
	}

	inline size_t append(std::string &buffer, std::string_view text, size_t limit)
	{
		const auto old = buffer.size();
		if(limit && text.size() >= limit)
			buffer.assign(text.substr(boundary(text, text.size() - limit)));
		else
		{
			if(limit && old > limit - text.size())
				buffer.erase(0, boundary(buffer, old - (limit - text.size())));
			buffer.append(text);
		}
		return old + text.size() - buffer.size();
	}

	enum class edit { none, replace, extend };

	// One cached textbox shared by all rows. Keep the saved buffer intact.
	// Leave headroom so a rolling buffer can append without rewrapping every line.
	struct cache
	{
		static constexpr size_t max_view = 32 * 1024;
		std::string shown;
		size_t offset = 0;
		bool expired = false;
		void trimmed(size_t bytes)
		{
			if(bytes > offset) expired = true;
			offset -= (std::min)(offset, bytes);
		}
		void reset() { offset = 0; expired = false; }

		template<class Replace, class Extend>
		edit sync(std::string_view buffer, bool full, Replace replace, Extend extend)
		{
			if(full || offset > buffer.size()) reset();
			if(!full && (buffer.size() - offset > max_view || (expired && buffer.size() > 4096)))
			{
				offset = boundary(buffer, buffer.size() - (std::min)(buffer.size(), max_view) / 2);
				auto end = buffer.substr(offset, 512).find('\n');
				if(end != buffer.npos && offset + end + 1 < buffer.size()) offset += end + 1;
			}
			expired = false;
			auto next = buffer.substr(offset);
			if(next == shown) return edit::none;
			if(!shown.empty() && next.starts_with(shown))
			{
				auto tail = next.substr(shown.size());
				extend(tail);
				shown.append(tail);
				return edit::extend;
			}
			replace(next);
			shown.assign(next);
			return edit::replace;
		}
	};
}
