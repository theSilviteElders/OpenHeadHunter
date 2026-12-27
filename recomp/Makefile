# recomp/ -- static SH-4 -> C reference and test bench (1210)
# (1670) aus dem Installationsverzeichnis (headhunter --install), sonst dump_v2
ROM     ?= $(firstword $(wildcard ../install/disc1/1ST_READ.BIN) ../../dump_v2/cd1/1ST_READ.BIN)
PY      ?= python3
CFLAGS  ?= -O1 -g -w -std=gnu11 -frounding-math -I. -I../sdk/include
ENTRIES  = 8c08ad90 8c09aeb2 8c09aee0 8c011216 8c0a78d4 8c020158 8c09a1a0 8c09a69c 8c07c19c 8c0b6cc4 8c0b6d16 8c0a8198 8c097a9a 8c0963de 8c03a1d0 8c124170 8c124210 8c0f2cb0 8c0f2748 8c0f27f4 8c0f2860 8c098d44 8c0ba718 8c0b9df8 8c0bc3c0 8c0bbaa0 8c0ba8d8 8c0bfd46 8c011236 8c0bc854 8c0bcf24 8c0117b8 8c0c25a8 8c0c1c10 8c0c19d0 8c0c1864 8c0c1de8 8c0433bc 8c043330 8c04366c 8c06c05c 8c0209a8 8c037828 8c049c4c 8c0e3d6c 8c094454 8c0bd5f8 8c0cf654 8c0d4c90 8c045f7c 8c046664 8c0440b0 8c045900 8c043e70 8c132218 8c12fcf0 8c126a74 8c0444e0 8c0a0544 8c0a08ec 8c045092 8c096814 8c03e054 8c03e308 8c041114 8c0798b0 8c0f9058 8c0f939c

all: bench

build/entries.txt:
	mkdir -p build
	ls ../../ghidra_output/cd1/1ST_READ.BIN/ | sed -n 's/^FUN_\(8c[0-9a-f]*\)\.c$$/\1/p' | sort -u > $@

build/rom_funcs.c: sh4rec.py build/entries.txt extra_entries.txt Makefile
	$(PY) sh4rec.py --rom $(ROM) --entries-file build/entries.txt --extra extra_entries.txt --max 2000 --out $@ $(ENTRIES)

build/bench: bench/bench.c build/rom_funcs.c sh4rt.c sh4rt.h ../src/traffic_geom.h ../src/dc_rng.c ../src/dc_rng.h ../src/bike_drive_math.h ../src/aoa_loader.c ../src/aoa_loader.h ../src/agd_parse.c ../src/agd_loader.h ../src/act_loader.c ../src/act_loader.h ../src/act_sweep.c ../src/act_sweep.h ../src/act_poly_clip.c ../src/act_poly_clip.h ../src/act_vehicle.c ../src/act_vehicle.h ../src/bike_profile.c ../src/bike_profile.h ../src/ppf_loader.c ../src/ppf_loader.h ../src/aad_loader.c ../src/aad_loader.h ../src/cani_loader.c ../src/cani_loader.h ../src/acm_loader.c ../src/acm_loader.h ../src/txt_loader.c ../src/txt_loader.h ../src/ama_loader.c ../src/ama_loader.h ../src/avt_loader.c ../src/avt_loader.h ../src/seq_loader.c ../src/seq_loader.h ../src/vfs.c ../src/vfs.h
	$(CC) $(CFLAGS) -o $@ bench/bench.c build/rom_funcs.c sh4rt.c ../src/dc_rng.c ../src/aoa_loader.c ../src/agd_parse.c ../src/act_loader.c ../src/act_sweep.c ../src/act_poly_clip.c ../src/act_vehicle.c ../src/bike_profile.c ../src/ppf_loader.c ../src/aad_loader.c ../src/cani_loader.c ../src/acm_loader.c ../src/txt_loader.c ../src/ama_loader.c ../src/avt_loader.c ../src/seq_loader.c ../src/vfs.c -lm

bench: build/bench
	@grep -q 'return atan2f(-dx, -dz);' ../src/object.h || { echo 'object.h: obj_yaw_for_direction geaendert -- bench.c nachziehen'; exit 1; }
	@$(PY) ../tools/hh_data.py > /dev/null   # (1670) baut install/assets_view, falls noetig
	./build/bench $(ROM)

# (1792) zweite Meinung: dieselben ROM-Funktionen durch den Interpreter von
# DreamcastRecompiled (MIT, lokaler Klon, nicht im Repo).  make dcrdiff [DCR=<klon>]
DCR     ?= ../.claude/work/ref/DreamcastRecompiled
DCRRT    = dc_runtime dc_sh4_interp dc_arm7 dc_native_overrides dcr_plugin_host
build/dcr_%.o: $(DCR)/runtime/%.cpp
	mkdir -p build
	$(CXX) -std=c++20 -O1 -w -ffp-contract=off -I$(DCR)/runtime/include -c -o $@ $<
build/ref_funcs.o: build/rom_funcs.c sh4rt.h
	$(CC) $(CFLAGS) -c -o $@ build/rom_funcs.c
build/ref_sh4rt.o: sh4rt.c sh4rt.h
	$(CC) $(CFLAGS) -c -o $@ sh4rt.c
build/dcr_diff: bench/dcr_diff.cpp build/ref_funcs.o build/ref_sh4rt.o $(DCRRT:%=build/dcr_%.o)
	$(CXX) -std=c++20 -O1 -g -w -frounding-math -I. -I$(DCR)/runtime/include -o $@ $^ -ldl -lpthread -lm
dcrdiff: build/dcr_diff
	./build/dcr_diff $(ROM)

# alle uebersetzbaren Funktionen des ROM statt nur der des Pruefstands
build/rom_all.c: sh4rec.py build/entries.txt extra_entries.txt
	$(PY) sh4rec.py --rom $(ROM) --entries-file build/entries.txt --extra extra_entries.txt --max 20000 --out $@ $$(cat build/entries.txt extra_entries.txt | sed 's/#.*//' | grep -oE '8c[0-9a-f]{6}' | sort -u)
build/ref_all.o: build/rom_all.c sh4rt.h
	$(CC) $(filter-out -g,$(CFLAGS)) -c -o $@ build/rom_all.c
build/dcr_diff_all: bench/dcr_diff.cpp build/ref_all.o build/ref_sh4rt.o $(DCRRT:%=build/dcr_%.o)
	$(CXX) -std=c++20 -O1 -w -frounding-math -I. -I$(DCR)/runtime/include -o $@ $^ -ldl -lpthread -lm
dcrdiff-all: build/dcr_diff_all
	./build/dcr_diff_all $(ROM)

clean:
	rm -rf build

.PHONY: all bench dcrdiff dcrdiff-all clean
