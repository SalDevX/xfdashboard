test_tiling = executable(
  'test-tiling',
  [
    'test-tiling.c',
    '..' / 'libxfdashboard' / 'tiling.c',
  ],
  include_directories: [
    include_directories('..'),
  ],
  dependencies: [
    glib,
    gtk,
  ],
  install: false,
)

test('tiling', test_tiling)

test_model = executable(
  'test-model',
  [
    'test-model.c',
  ],
  include_directories: [
    include_directories('..'),
  ],
  dependencies: [
    libxfdashboard_dep,
  ],
  install: false,
)

test('model', test_model)
