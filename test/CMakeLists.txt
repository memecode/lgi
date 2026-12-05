add_subdirectory(HtmlEditor)
add_subdirectory(HtmlViewer)
add_subdirectory(ScriptingUnitTests)

if (APPLE)
	add_executable(LgiMacPrintTest MacPrint/PrintTest.mm)
	target_link_libraries(LgiMacPrintTest lgi)
	set_target_properties(LgiMacPrintTest PROPERTIES EXCLUDE_FROM_ALL TRUE)
endif()
