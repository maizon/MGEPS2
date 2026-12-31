CC ?= gcc
CFLAGS ?= -std=c99 -Wall -Wextra -Werror -O2 -Iinclude

CORE_SRC := src/arena.c src/math3d.c src/chunk.c src/stream.c src/camera.c src/collision.c src/render_queue.c src/vram.c src/input.c src/profiler.c src/entity.c src/mesh.c src/chunk_io.c src/animation.c src/vehicle.c src/audio.c src/save.c src/ai.c src/script.c src/hud.c src/character.c src/fmv.c src/fx.c src/chunk_cache.c src/texquant.c src/visgrid.c src/mgtx.c src/vu1_ref.c src/clip.c src/cmdlist.c src/fmv_ipu.c src/race.c src/disc_stream.c src/terrain.c src/sky.c src/lighting.c src/material_presets.c src/quality_governor.c src/skinning.c src/rebirth.c

.PHONY: test bench clean ps2-check

test: build/test_batch_capacity build/test_core build/test_systems build/test_chunk_io build/test_anim_vehicle build/test_gameplay build/test_world build/test_fmv build/test_fx build/test_render build/test_save_world build/test_chunk_cache build/test_round48_core build/test_texquant build/test_visgrid build/test_mgtx build/test_audit_p0 build/test_audit_p1 build/test_vu1_ref build/test_clip_cmdlist build/test_stream_long build/test_fmv_ipu build/test_race build/test_disc_stream build/test_terrain build/test_sky build/test_lighting build/test_material_presets build/test_quality_governor build/test_rebirth
	./build/test_batch_capacity
	./build/test_core
	./build/test_systems
	./build/test_chunk_io
	./build/test_anim_vehicle
	./build/test_gameplay
	./build/test_world
	./build/test_fmv
	./build/test_fx
	./build/test_render
	./build/test_save_world
	./build/test_chunk_cache
	./build/test_round48_core
	./build/test_texquant
	./build/test_visgrid
	./build/test_mgtx
	./build/test_audit_p0
	./build/test_audit_p1
	./build/test_vu1_ref
	./build/test_clip_cmdlist
	./build/test_stream_long
	./build/test_fmv_ipu
	./build/test_race
	./build/test_disc_stream
	./build/test_terrain
	./build/test_sky
	./build/test_lighting
	./build/test_material_presets
	./build/test_quality_governor
	./build/test_rebirth
	python3 tests/test_city_editor.py
	python3 tests/test_mgtx_cross.py
	python3 tests/test_make_iso.py
	python3 tests/test_pack_city.py
	python3 tests/test_chunk_tool.py
	python3 tests/test_texture_tool.py
	python3 tests/test_vu1_shader_contract.py
	python3 tools/chunk_tool.py /tmp/mgeps2_chunk_teste.bin > /dev/null
	python3 tools/chunk_tool.py --check /tmp/mgeps2_chunk_teste.bin > /dev/null
	./build/test_chunk_io /tmp/mgeps2_chunk_teste.bin
	python3 tools/chunk_tool.py --obj tests/cubo.obj /tmp/mgeps2_cubo.mgck > /dev/null
	./build/test_chunk_io /tmp/mgeps2_cubo.mgck > /dev/null

build/test_chunk_io: tests/test_chunk_io.c $(CORE_SRC)
	mkdir -p build
	$(CC) $(CFLAGS) tests/test_chunk_io.c $(CORE_SRC) -lm -o $@

build/test_anim_vehicle: tests/test_anim_vehicle.c $(CORE_SRC)
	mkdir -p build
	$(CC) $(CFLAGS) tests/test_anim_vehicle.c $(CORE_SRC) -lm -o $@

build/test_gameplay: tests/test_gameplay.c $(CORE_SRC)
	mkdir -p build
	$(CC) $(CFLAGS) tests/test_gameplay.c $(CORE_SRC) -lm -o $@

build/test_systems: tests/test_systems.c $(CORE_SRC)
	mkdir -p build
	$(CC) $(CFLAGS) tests/test_systems.c $(CORE_SRC) -lm -o $@

build/test_batch_capacity: tests/test_batch_capacity.c
	mkdir -p build
	$(CC) $(CFLAGS) tests/test_batch_capacity.c -o $@

build/test_core: tests/test_core.c $(CORE_SRC)
	mkdir -p build
	$(CC) $(CFLAGS) tests/test_core.c $(CORE_SRC) -lm -o $@

# Fase 2: compilar para o PS2 exige a toolchain PS2SDK instalada.
ps2-check:
	@if [ -z "$$PS2DEV" ]; then \
		echo "PS2DEV nao definido: instale a toolchain PS2SDK (fase 2 do roadmap)"; \
		exit 1; \
	fi
	@echo "PS2DEV=$$PS2DEV"

clean:
	rm -rf build

bench: build/bench_core
	./build/bench_core

build/bench_core: tests/bench_core.c $(CORE_SRC)
	mkdir -p build
	$(CC) $(CFLAGS) tests/bench_core.c $(CORE_SRC) -lm -o $@

build/test_world: tests/test_world.c $(CORE_SRC)
	mkdir -p build
	$(CC) $(CFLAGS) tests/test_world.c $(CORE_SRC) -lm -o $@

build/test_fmv: tests/test_fmv.c $(CORE_SRC)
	mkdir -p build
	$(CC) $(CFLAGS) tests/test_fmv.c $(CORE_SRC) -lm -o $@

build/test_fx: tests/test_fx.c $(CORE_SRC)
	mkdir -p build
	$(CC) $(CFLAGS) tests/test_fx.c $(CORE_SRC) -lm -o $@

build/test_render: tests/test_render.c $(CORE_SRC)
	mkdir -p build
	$(CC) $(CFLAGS) tests/test_render.c $(CORE_SRC) -lm -o $@

build/test_save_world: tests/test_save_world.c $(CORE_SRC)
	mkdir -p build
	$(CC) $(CFLAGS) tests/test_save_world.c $(CORE_SRC) -lm -o $@

build/test_chunk_cache: tests/test_chunk_cache.c $(CORE_SRC)
	mkdir -p build
	$(CC) $(CFLAGS) tests/test_chunk_cache.c $(CORE_SRC) -lm -o $@

build/test_round48_core: tests/test_round48_core.c $(CORE_SRC)
	mkdir -p build
	$(CC) $(CFLAGS) tests/test_round48_core.c $(CORE_SRC) -lm -o $@

build/test_texquant: tests/test_texquant.c $(CORE_SRC)
	mkdir -p build
	$(CC) $(CFLAGS) tests/test_texquant.c $(CORE_SRC) -lm -o $@

build/test_visgrid: tests/test_visgrid.c $(CORE_SRC)
	mkdir -p build
	$(CC) $(CFLAGS) tests/test_visgrid.c $(CORE_SRC) -lm -o $@

build/test_mgtx: tests/test_mgtx.c $(CORE_SRC)
	mkdir -p build
	$(CC) $(CFLAGS) tests/test_mgtx.c $(CORE_SRC) -lm -o $@

build/test_audit_p0: tests/test_audit_p0.c $(CORE_SRC)
	mkdir -p build
	$(CC) $(CFLAGS) tests/test_audit_p0.c $(CORE_SRC) -lm -o $@

build/test_audit_p1: tests/test_audit_p1.c $(CORE_SRC)
	mkdir -p build
	$(CC) $(CFLAGS) tests/test_audit_p1.c $(CORE_SRC) -lm -o $@

build/test_vu1_ref: tests/test_vu1_ref.c $(CORE_SRC)
	mkdir -p build
	$(CC) $(CFLAGS) tests/test_vu1_ref.c $(CORE_SRC) -lm -o $@

build/test_clip_cmdlist: tests/test_clip_cmdlist.c $(CORE_SRC)
	mkdir -p build
	$(CC) $(CFLAGS) tests/test_clip_cmdlist.c $(CORE_SRC) -lm -o $@

build/test_stream_long: tests/test_stream_long.c $(CORE_SRC)
	mkdir -p build
	$(CC) $(CFLAGS) tests/test_stream_long.c $(CORE_SRC) -lm -o $@

build/test_fmv_ipu: tests/test_fmv_ipu.c $(CORE_SRC)
	mkdir -p build
	$(CC) $(CFLAGS) tests/test_fmv_ipu.c $(CORE_SRC) -lm -o $@

build/test_race: tests/test_race.c $(CORE_SRC)
	mkdir -p build
	$(CC) $(CFLAGS) tests/test_race.c $(CORE_SRC) -lm -o $@

build/test_disc_stream: tests/test_disc_stream.c $(CORE_SRC)
	mkdir -p build
	$(CC) $(CFLAGS) tests/test_disc_stream.c $(CORE_SRC) -lm -o $@

build/test_terrain: tests/test_terrain.c $(CORE_SRC)
	mkdir -p build
	$(CC) $(CFLAGS) tests/test_terrain.c $(CORE_SRC) -lm -o $@

build/test_sky: tests/test_sky.c $(CORE_SRC)
	mkdir -p build
	$(CC) $(CFLAGS) tests/test_sky.c $(CORE_SRC) -lm -o $@

build/test_lighting: tests/test_lighting.c $(CORE_SRC)
	mkdir -p build
	$(CC) $(CFLAGS) tests/test_lighting.c $(CORE_SRC) -lm -o $@

build/test_material_presets: tests/test_material_presets.c $(CORE_SRC)
	$(CC) $(CFLAGS) tests/test_material_presets.c $(CORE_SRC) -lm -o $@

build/test_quality_governor: tests/test_quality_governor.c $(CORE_SRC)
	mkdir -p build
	$(CC) $(CFLAGS) tests/test_quality_governor.c $(CORE_SRC) -lm -o $@

build/test_rebirth: tests/test_rebirth.c $(CORE_SRC)
	mkdir -p build
	$(CC) $(CFLAGS) tests/test_rebirth.c $(CORE_SRC) -lm -o $@
