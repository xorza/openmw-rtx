# What knows nothing of the game, the engine or the system, a library a concern: each names the standard library, glm
# where it is maths, and its neighbours here, and `openmw_add_library` refuses it anything else. No library stands in
# this folder itself (`docs/architecture.md`, "A part is named by what it knows").
add_subdirectory(language)
add_subdirectory(bytes)
add_subdirectory(hash)
add_subdirectory(text)
add_subdirectory(time)
add_subdirectory(random)
add_subdirectory(vitals)
add_subdirectory(locking)
add_subdirectory(containers)
add_subdirectory(math)
