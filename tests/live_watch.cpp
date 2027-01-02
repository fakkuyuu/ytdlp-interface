#include "live_watch.hpp"
#include <iostream>

int main(int argc, char **argv)
{
	// The Windows integration test launches this executable as a stand-in for
	// yt-dlp. Handle those child invocations here instead of recursively running
	// the test suite.
	if(argc > 1)
	{
		auto has = [&](std::string_view option) {
			for(int i = 1; i < argc; ++i) if(argv[i] == option) return true;
			return false;
		};
		if(has("--flat-playlist"))
		{
			std::cout << R"json({"id":"0123456789_","title":"Live","live_status":"is_live","channel":"Test channel"})json" << std::endl;
			return 0;
		}
		if(has("--live-from-start"))
		{
			std::cout << "ERROR: fixture recording start failure" << std::endl;
			return 1;
		}
		if(has("--no-live-from-start"))
		{
			std::cout << "LW_OPEN:0123456789_" << std::endl;
			std::cout << R"(LW_CHANNEL:"Test channel")" << std::endl;
			std::cout << R"(LW_TITLE:"Recorded title")" << std::endl;
			std::cout << "LW_BYTES:12345" << std::endl;
			std::cout << R"(LW_FILE:"D:\\Custom path\\test.mkv")" << std::endl;
			std::cout << "LW_SAVED:0123456789_" << std::endl;
			return 0;
		}
		return 2;
	}
	test_live_watch();
	return 0;
}
