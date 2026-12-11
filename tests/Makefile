CXX ?= c++
CXXFLAGS ?= -std=c++17 -Wall -Wextra -Werror -O1

.PHONY: test clean
test: test_path_tracker
	./test_path_tracker

test_path_tracker: test_path_tracker.cpp ../components/roode/path_tracker.h
	$(CXX) $(CXXFLAGS) -o $@ test_path_tracker.cpp

clean:
	rm -f test_path_tracker
