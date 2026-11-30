qt_add_executable(ChantFlow
    main.cpp
)
target_link_libraries(ChantFlow PRIVATE cword_core Qt6::Widgets)
target_compile_features(ChantFlow PRIVATE cxx_std_17)

if(WIN32)
    set_target_properties(ChantFlow PROPERTIES WIN32_EXECUTABLE TRUE)
endif()
install(TARGETS ChantFlow RUNTIME DESTINATION bin BUNDLE DESTINATION .)
