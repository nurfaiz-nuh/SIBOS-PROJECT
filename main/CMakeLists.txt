set(sources
    main.cpp
    core0_task.c
    core1_task.cpp
)

list(TRANSFORM sources PREPEND "src/")

idf_component_register(
    SRCS ${sources}
    INCLUDE_DIRS "include"
)
