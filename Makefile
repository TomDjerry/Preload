CXX=g++
CXXFLAGS=-O2 -Wall -Wextra -std=c++17

TARGET=translation
SRC=translation.cpp kaslr_break.cpp

all: $(TARGET)

$(TARGET): $(SRC)
	$(CXX) $(CXXFLAGS) $(SRC) -o $(TARGET)

clean:
	rm -f $(TARGET)
