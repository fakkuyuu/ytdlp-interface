#pragma once
inline constexpr char live_test_options[] =
	R"args([fixture] -f "bv[height<=720]+ba/b" --sleep-interval 15 --max-sleep-interval 60 --write-subs --sub-langs "en,ja,live_chat" -o "Test path/%(title)s.%(ext)s")args";
