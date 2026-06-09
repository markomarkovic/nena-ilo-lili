PIO = uv run --with "platformio>=6.1" pio

.PHONY: build upload monitor clean format

build:
	$(PIO) run

upload:
	$(PIO) run -t upload

monitor:
	$(PIO) device monitor

clean:
	$(PIO) run -t clean

format:
	clang-format -i src/*.cpp
