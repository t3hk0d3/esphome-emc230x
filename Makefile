# All checks. Nothing here needs a board or the network.

COMPONENT := components/emc230x
TEST := $(COMPONENT)/test
BUILD := build
# The core: no ESPHome includes, so it builds on the PC.
CORE := $(wildcard $(COMPONENT)/registers.cpp $(COMPONENT)/driver.cpp)
CXXFLAGS := -std=c++20 -g -Wall -Wextra -Werror -fsanitize=address,undefined
FORMATTED := $(shell find $(COMPONENT) -name '*.h' -o -name '*.cpp')
EXAMPLES := examples/timer.yaml examples/on-request.yaml

.PHONY: test test-cpp test-yaml lint compile

test: test-cpp test-yaml

test-cpp: $(BUILD)/tests
	$(BUILD)/tests --gtest_brief=1

$(BUILD)/tests: $(wildcard $(TEST)/*.cpp $(TEST)/*.h $(COMPONENT)/*.h) $(CORE)
	mkdir -p $(BUILD)
	$(CXX) $(CXXFLAGS) -I$(COMPONENT) $(wildcard $(TEST)/*.cpp) $(CORE) -lgtest -lgtest_main -o $@

test-yaml:
	python3 -m pytest -q -p no:cacheprovider $(TEST)

lint:
	clang-format --dry-run -Werror $(FORMATTED)

# Without network, so that a build can never download anything unnoticed.
compile:
	unshare -rn esphome compile $(EXAMPLES)
