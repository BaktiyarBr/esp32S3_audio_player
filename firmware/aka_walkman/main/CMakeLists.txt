# No REQUIRES on purpose: main then depends on every component.
idf_component_register(SRCS app_main.c INCLUDE_DIRS .)
