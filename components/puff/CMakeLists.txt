idf_component_register(SRCS "puff.c" INCLUDE_DIRS ".")
target_compile_options(${COMPONENT_LIB} PRIVATE -Wno-error -Wno-unused-but-set-variable -Wno-sign-compare)
