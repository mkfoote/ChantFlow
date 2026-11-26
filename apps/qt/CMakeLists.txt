qt_add_executable(CWordQt
    main.cpp
)
target_link_libraries(CWordQt PRIVATE cword_core Qt6::Widgets)
target_compile_features(CWordQt PRIVATE cxx_std_17)

if(WIN32)
    set_target_properties(CWordQt PROPERTIES WIN32_EXECUTABLE TRUE)
endif()
install(TARGETS CWordQt RUNTIME DESTINATION bin BUNDLE DESTINATION .)
