CXX      := g++
CXXFLAGS := -std=c++17 -Wall -Wextra -g
LDFLAGS  := -lpthread -lrt -lsfml-graphics -lsfml-window -lsfml-system

all: arbiter hip asp

arbiter: arbiter.cpp GameUi.cpp
	$(CXX) $(CXXFLAGS) -o $@ $^ $(LDFLAGS)

hip: hip.cpp
	$(CXX) $(CXXFLAGS) -o $@ $< $(LDFLAGS)

asp: asp.cpp
	$(CXX) $(CXXFLAGS) -o $@ $< $(LDFLAGS)

clean:
	rm -f arbiter hip asp