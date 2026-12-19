# extension_library_name(<target>): the file name godot/<name>.gdextension looks for.
# macOS one library for both processors, libX.dylib; elsewhere the system and the
# processor are in the name (libX.linux.arm64.so, X.windows.x86_64.dll).
function(extension_library_name target)
	set(arch "${CMAKE_SYSTEM_PROCESSOR}")
	if(arch MATCHES "^(aarch64|arm64|ARM64)$")
		set(arch arm64)
	elseif(arch MATCHES "^(x86_64|AMD64|amd64)$")
		set(arch x86_64)
	endif()
	set_target_properties(${target} PROPERTIES PREFIX "lib" OUTPUT_NAME "${target}")
	if(CMAKE_SYSTEM_NAME STREQUAL "Linux")
		set_target_properties(${target} PROPERTIES OUTPUT_NAME "${target}.linux.${arch}")
	elseif(WIN32)
		set_target_properties(${target} PROPERTIES PREFIX "" OUTPUT_NAME "${target}.windows.${arch}")
		# (WIN-BINDING) godot-cpp links Windows DLLs with -Wl,--gc-sections (cmake/windows.cmake).
		# With llvm-mingw's lld that drops the start-up code of godot-cpp's engine-class
		# registrations (inline static members, each in a COMDAT nothing references): no engine
		# class gets instance binding callbacks, and every engine Object handed to the DLL fails
		# "Cannot find instance binding callbacks for class 'MultiMesh'". godot-cpp's flag comes
		# after the target's own on the link line, so it is turned round where it is declared.
		if(TARGET godot-cpp AND NOT MSVC)
			get_target_property(_godot_cpp_links godot-cpp INTERFACE_LINK_OPTIONS)
			if(_godot_cpp_links)
				string(REPLACE "-Wl,--gc-sections" "-Wl,--no-gc-sections" _godot_cpp_links "${_godot_cpp_links}")
				set_target_properties(godot-cpp PROPERTIES INTERFACE_LINK_OPTIONS "${_godot_cpp_links}")
			endif()
		endif()
	endif()
endfunction()
