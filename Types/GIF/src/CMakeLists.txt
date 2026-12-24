target_sources(GIF PRIVATE
	gif.cpp
	GIFFile.cpp
	PanelInformation.cpp
	PanelFrames.cpp
	stb_image_impl.cpp)

if (MSVC)
	set_source_files_properties(stb_image_impl.cpp PROPERTIES COMPILE_FLAGS "/w")
else()
	# COMPILE_FLAGS is appended after target flags, so -w wins over -Wall.
	set_source_files_properties(stb_image_impl.cpp PROPERTIES COMPILE_FLAGS "-w")
endif()
