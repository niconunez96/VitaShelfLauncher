CC ?= gcc
CFLAGS ?= -std=c11 -Wall -Wextra -Werror -pedantic -Iinclude
CORE = src/core/vitashelflauncher.c src/core/vita_titles.c src/core/vita_stores.c src/core/integrations.c src/core/library_preferences.c src/core/image_batch.c
TEST = build/test_core

.PHONY: test test-image-batch test-i18n test-preferences test-integrations test-image-service-auth test-local-library test-vita-stores test-ui test-vita-lifecycle test-assets test-renderer test-release-automation clean

test: $(TEST) test-update test-image-batch test-i18n test-preferences test-integrations test-image-service-auth test-local-library test-vita-stores test-ui test-vita-lifecycle test-release-automation test-savestates
	$(TEST)

.PHONY: test-update
test-update:
	mkdir -p build
	$(CC) $(CFLAGS) src/core/update.c tests/test_update.c -o build/test_update
	build/test_update
	python3 tests/test_stamp_release.py

.PHONY: test-savestates
NATIVE_SAVE = src/vita/native_save_store.c src/vita/native_save_archive.c
NATIVE_LIBS = $$(pkg-config --libs libzip) -pthread
.PHONY: test-native-saves
test-native-saves: build/test_native_save_store build/test_native_save_archive build/test_native_save_vita_layout
	build/test_native_save_store
	build/test_native_save_archive
	build/test_native_save_vita_layout
	python3 -B tests/test_native_save_scratch.py
	python3 tests/test_native_save_independent.py

build/test_native_save_vita_layout: src/core/vitashelflauncher.c src/core/savestates.c src/vita/savestate_store.c $(NATIVE_SAVE) tests/test_native_save_store.c
	@mkdir -p build
	$(CC) $(CFLAGS) -DVP_NATIVE_VITA_LAYOUT -Isrc/vita $$(pkg-config --cflags libzip) $^ $(NATIVE_LIBS) -o $@

build/test_native_save_store: src/core/vitashelflauncher.c src/core/savestates.c src/vita/savestate_store.c $(NATIVE_SAVE) tests/test_native_save_store.c
	@mkdir -p build
	$(CC) $(CFLAGS) -Isrc/vita $$(pkg-config --cflags libzip) $^ $(NATIVE_LIBS) -o $@

build/test_native_save_archive: src/core/vitashelflauncher.c src/core/savestates.c src/vita/savestate_store.c $(NATIVE_SAVE) tests/test_native_save_archive.c
	@mkdir -p build
	$(CC) $(CFLAGS) -Isrc/vita $$(pkg-config --cflags libzip) $^ $(NATIVE_LIBS) -o $@

test-savestates: build/test_savestates build/test_savestate_store build/test_savestate_store_limited build/test_savestate_session build/test_savestate_sync build/test_savestate_sync_limited build/test_savestate_ui test-native-saves
	build/test_savestates
	build/test_savestate_store
	build/test_savestate_store_limited
	build/test_savestate_session
	build/test_savestate_sync
	build/test_savestate_sync_limited
	build/test_savestate_ui
	python3 tests/test_savestate_http.py
	python3 tests/test_savestate_publication.py
	python3 tests/test_savestate_retry.py

build/test_savestates: src/core/vitashelflauncher.c src/core/savestates.c tests/test_savestates.c include/savestates.h
	@mkdir -p build
	$(CC) $(CFLAGS) src/core/vitashelflauncher.c src/core/savestates.c tests/test_savestates.c -o $@

build/test_savestate_store: src/core/vitashelflauncher.c src/core/savestates.c src/vita/savestate_store.c tests/test_savestate_store.c
	@mkdir -p build
	$(CC) $(CFLAGS) -Isrc/vita src/core/vitashelflauncher.c src/core/savestates.c src/vita/savestate_store.c tests/test_savestate_store.c -o $@

build/test_savestate_store_limited: src/core/vitashelflauncher.c src/core/savestates.c src/vita/savestate_store.c tests/test_savestate_store.c tests/savestate_snprintf_stub.c
	@mkdir -p build
	$(CC) $(CFLAGS) -Isrc/vita -Dsnprintf=vp_test_snprintf $^ -o $@

build/test_savestate_session: src/core/vitashelflauncher.c src/core/savestates.c src/vita/savestate_session.c tests/test_savestate_session.c src/vita/savestate_sync.h
	@mkdir -p build
	$(CC) $(CFLAGS) -Isrc/vita src/core/vitashelflauncher.c src/core/savestates.c src/vita/savestate_session.c tests/test_savestate_session.c -o $@

build/test_savestate_sync: src/core/vitashelflauncher.c src/core/savestates.c src/vita/savestate_sync.c src/vita/savestate_store.c $(NATIVE_SAVE) tests/test_savestate_sync.c
	@mkdir -p build
	$(CC) $(CFLAGS) -Isrc/vita $$(pkg-config --cflags libzip) $^ $(NATIVE_LIBS) -o $@

build/test_savestate_sync_limited: src/core/vitashelflauncher.c src/core/savestates.c src/vita/savestate_sync.c src/vita/savestate_store.c $(NATIVE_SAVE) tests/test_savestate_sync.c tests/savestate_snprintf_stub.c
	@mkdir -p build
	$(CC) $(CFLAGS) -Isrc/vita $$(pkg-config --cflags libzip) -Dsnprintf=vp_test_snprintf $^ $(NATIVE_LIBS) -o $@

build/test_savestate_ui: src/vita/ui_presentation.c src/core/i18n.c tests/test_savestate_ui.c
	@mkdir -p build
	$(CC) $(CFLAGS) -Isrc/vita src/vita/ui_presentation.c src/core/i18n.c tests/test_savestate_ui.c -lm -o $@

test-i18n: build/test_i18n
	build/test_i18n

build/test_i18n: src/core/i18n.c include/i18n.h tests/test_i18n.c
	@mkdir -p build
	$(CC) $(CFLAGS) src/core/i18n.c tests/test_i18n.c -o $@

test-preferences: build/test_library_preferences
	build/test_library_preferences

build/test_library_preferences: src/core/library_preferences.c src/core/vitashelflauncher.c include/library_preferences.h include/vitashelflauncher.h tests/test_library_preferences.c
	@mkdir -p build
	$(CC) $(CFLAGS) src/core/library_preferences.c src/core/vitashelflauncher.c tests/test_library_preferences.c -o $@

test-integrations: build/test_integrations
	build/test_integrations

build/test_integrations: src/core/integrations.c tests/test_integrations.c include/integrations.h
	@mkdir -p build
	$(CC) $(CFLAGS) src/core/integrations.c tests/test_integrations.c -o $@

test-image-batch:
	python3 tests/test_image_batch_transport.py
	python3 -B tests/test_image_single_http.py

test-image-service-auth: build/test_image_service_auth
	build/test_image_service_auth

build/test_image_service_auth: src/core/image_service_auth.c include/image_service_auth.h tests/test_image_service_auth.c
	@mkdir -p build
	$(CC) $(CFLAGS) src/core/image_service_auth.c tests/test_image_service_auth.c -o $@

test-local-library: build/test_local_library build/test_rom_folders
	build/test_local_library
	build/test_rom_folders

build/test_rom_folders: src/core/vitashelflauncher.c src/core/vita_titles.c src/vita/rom_folders.c tests/test_rom_folders.c
	mkdir -p build
	$(CC) $(CFLAGS) -Isrc/vita $^ -o $@

build/test_local_library: src/core/vita_titles.c src/core/vitashelflauncher.c src/vita/local_library.c tests/test_local_library.c include/vita_titles.h
	@mkdir -p build
	$(CC) $(CFLAGS) -Isrc/vita src/core/vitashelflauncher.c src/core/vita_titles.c src/vita/local_library.c tests/test_local_library.c -o $@

test-vita-stores: build/test_vita_stores
	build/test_vita_stores

build/test_vita_stores: src/core/vitashelflauncher.c src/core/vita_titles.c src/core/vita_stores.c include/vita_stores.h tests/test_vita_stores.c
	@mkdir -p build
	$(CC) $(CFLAGS) src/core/vitashelflauncher.c src/core/vita_titles.c src/core/vita_stores.c tests/test_vita_stores.c -o $@

test-release-automation:
	python3 tests/test_release_automation.py

test-ui: build/test_presentation build/test_catalog_cache
	build/test_presentation
	build/test_catalog_cache
	python3 tests/test_ui_assets.py

test-vita-lifecycle:
	python3 tests/test_image_batch_transport.py
	python3 tests/test_vita_inet_pton.py
	python3 tests/test_image_service_logging.py
	python3 tests/test_http_connection_share.py
	python3 tests/test_http_perf_logging.py
	python3 tests/test_vita_render_lifecycle.py
	python3 tests/test_vita_t2_concurrency_probe.py
	python3 tests/test_vita_audio.py
	python3 tests/test_vita_download_tuning.py
	python3 tests/test_download_lifecycle.py
	python3 tests/test_vita_thread_priority.py
	python3 tests/test_romm_worker.py
	python3 tests/test_romm_pairing.py
	python3 tests/test_artwork_worker.py
	python3 tests/test_sync_progress.py
	python3 tests/test_settings_navigation.py
	python3 tests/test_vita_touch_navigation.py
	python3 tests/test_vita_controller_navigation.py
	python3 tests/test_library_independent.py
	python3 tests/test_cache_compatibility_independent.py

build/test_presentation: src/vita/ui_presentation.c src/vita/ui_presentation.h tests/test_presentation.c
	@mkdir -p build
	$(CC) $(CFLAGS) -Isrc/vita src/vita/ui_presentation.c tests/test_presentation.c -lm -o $@

build/test_catalog_cache: src/vita/catalog_cache.c src/vita/catalog_cache.h include/vitashelflauncher.h tests/test_catalog_cache.c
	@mkdir -p build
	$(CC) $(CFLAGS) -Isrc/vita src/vita/catalog_cache.c tests/test_catalog_cache.c -o $@

test-assets:
	GO111MODULE=off go test ./scripts/assetprep

# Optional host layout smoke test; requires Cairo and pkg-config, not VitaSDK.
test-renderer: build/test_renderer
	build/test_renderer

build/test_renderer: src/vita/ui_renderer.c src/vita/ui_renderer.h src/vita/ui_presentation.c src/vita/ui_presentation.h src/vita/ui_text.c src/vita/ui_text.h src/vita/ui_backdrop.c src/vita/ui_backdrop.h src/vita/savestate_session.c src/vita/savestate_sync.h src/core/vitashelflauncher.c src/core/vita_stores.c src/core/vita_titles.c include/vita_stores.h src/core/savestates.c include/savestates.h src/core/i18n.c tests/preview_renderer.c tests/ui_stubs/vita2d.h tests/ui_stubs/psp2/io/fcntl.h tests/ui_stubs/psp2/kernel/processmgr.h include/vitashelflauncher.h
	@mkdir -p build
	$(CC) $(CFLAGS) -DVP_UI_TESTING -Isrc/vita -Itests/ui_stubs $$(pkg-config --cflags cairo freetype2 libpng) src/core/vitashelflauncher.c src/core/vita_stores.c src/core/vita_titles.c src/core/savestates.c src/core/i18n.c src/vita/savestate_session.c src/vita/ui_presentation.c src/vita/ui_text.c src/vita/ui_backdrop.c src/vita/ui_renderer.c tests/preview_renderer.c $$(pkg-config --libs cairo freetype2 libpng) -lm -pthread -o $@

$(TEST): $(CORE) tests/test_core.c include/vitashelflauncher.h
	@mkdir -p build
	$(CC) $(CFLAGS) $(CORE) tests/test_core.c -o $(TEST)

clean:
	rm -rf build
