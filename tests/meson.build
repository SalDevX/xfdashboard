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
