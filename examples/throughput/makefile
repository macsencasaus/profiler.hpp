all: throughput-slow throughput-fast
.PHONY: all

throughput-slow: throughput.cpp ../../profiler.hpp
	c++ throughput.cpp -o throughput-slow

throughput-fast: throughput.cpp ../../profiler.hpp
	c++ throughput.cpp -o throughput-fast -O3
