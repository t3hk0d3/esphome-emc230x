# All checks. Nothing here needs a board or the network. `make -j test lint` runs them side by side.

COMPONENT := components/emc230x
TEST := $(COMPONENT)/test
BUILD := build
# The core has no ESPHome includes, so it builds on the PC.
SOURCES := $(COMPONENT)/registers.cpp $(COMPONENT)/tach_monitor.cpp $(COMPONENT)/search.cpp \
           $(COMPONENT)/fan_level.cpp $(COMPONENT)/driver.cpp $(wildcard $(TEST)/*.cpp)
OBJECTS := $(SOURCES:%.cpp=$(BUILD)/%.o)
CXXFLAGS := -std=c++20 -g -Wall -Wextra -Werror -fsanitize=address,undefined -I$(COMPONENT) -MMD -MP
FORMATTED := $(shell find $(COMPONENT) -name '*.h' -o -name '*.cpp')
EXAMPLES := examples/timer.yaml examples/on-request.yaml examples/rpm.yaml

.PHONY: test test-cpp test-yaml lint compile

test: test-cpp test-yaml

test-cpp: $(BUILD)/tests
	$(BUILD)/tests --gtest_brief=1

$(BUILD)/tests: $(OBJECTS)
	$(CXX) $(CXXFLAGS) $^ -lgtest -lgtest_main -o $@

$(BUILD)/%.o: %.cpp
	mkdir -p $(@D)
	$(CXX) $(CXXFLAGS) -c $< -o $@

-include $(OBJECTS:.o=.d)

test-yaml:
	python3 -m pytest -q -p no:cacheprovider -p no:asyncio $(TEST)

lint:
	clang-format --dry-run -Werror $(FORMATTED)

# Without network, so that a build can never download anything unnoticed. At low priority, because ESP-IDF uses every
# core.
compile: $(EXAMPLES:%=compile/%)

compile/%:
	unshare -rn nice -n 15 esphome compile $*
