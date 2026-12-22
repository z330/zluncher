# launcher_runner.cpp and album_stream_test.cpp are programs of their own.
TESTS_SOURCES := $(filter-out tests/launcher_runner.cpp tests/album_stream_test.cpp,$(wildcard tests/*.cpp))
