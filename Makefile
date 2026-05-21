CXX      = g++
CXXFLAGS = -std=c++17 -O3 -march=native -Wall -Wextra -pthread
TARGET   = bobail

SRCS = main.cpp game.cpp tt.cpp engine.cpp
OBJS = $(SRCS:.cpp=.o)

all: $(TARGET)

$(TARGET): $(OBJS)
	$(CXX) $(CXXFLAGS) -o $@ $^

%.o: %.cpp
	$(CXX) $(CXXFLAGS) -c -o $@ $<

clean:
	rm -f $(OBJS) $(TARGET)

.PHONY: all clean
