# Convenience wrapper around the Python build and test scripts (macOS Apple Silicon).

PYTHON ?= python3
CONFIG ?= Release
BIN := build/xcode/sym/$(CONFIG)/ccAv1i

.PHONY: all lib test clean

all:
	$(PYTHON) tests/scripts/build_ext.py --config $(CONFIG)

lib:
	$(PYTHON) tests/scripts/build_lib.py

test: all
	$(PYTHON) tests/scripts/regression_boundaries.py --workers=1
	$(PYTHON) tests/bench/cbr_eval.py --workers=2 --timeout=300
	$(PYTHON) tests/scripts/test_public_api.py
	$(PYTHON) tests/scripts/test_kf_color_api.py

clean:
	rm -rf build/xcode
