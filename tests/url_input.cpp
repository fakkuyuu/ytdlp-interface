#include "../ytdlp-interface/url_input.hpp"
#include <cassert>

int main()
{
	using url_input::contains_whitespace;
	using url_input::should_reject;

	// Exact malformed queue entry that reproduced the crash.
	constexpr std::wstring_view crash_input = L"不死鳥 was_live -8UCzWVjm9E";
	assert(contains_whitespace(crash_input));
	assert(should_reject(crash_input, false));

	// Normal URLs and percent-encoded spaces remain accepted.
	assert(!contains_whitespace(L"https://www.youtube.com/watch?v=8UCzWVjm9E"));
	assert(!should_reject(L"https://example.com/My%20Video", false));
	assert(!should_reject(L"youtube.com/watch?v=8UCzWVjm9E", false));

	// Absolute local media paths may contain spaces.
	assert(!should_reject(L"C:\\Videos\\My Video.mp4", true));

	// Internal empty placeholder is not rejected.
	assert(!should_reject(L"", false));

	// Other whitespace characters are rejected in URL input.
	assert(should_reject(L"https://example.com/video\nnext", false));
	assert(should_reject(L"https://example.com/video\tname", false));
	assert(should_reject(L"https://example.com/動画　タイトル", false));
}
