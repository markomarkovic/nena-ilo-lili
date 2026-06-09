PIO = uv run --with "platformio>=6.1" pio

.PHONY: build upload monitor upmon clean format

build:
	$(PIO) run

upload:
	$(PIO) run -t upload

monitor:
	$(PIO) device monitor

upmon:
	$(PIO) run -t upload -t monitor

clean:
	$(PIO) run -t clean

format:
	clang-format -i src/*.cpp
