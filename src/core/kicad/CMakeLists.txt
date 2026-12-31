# KiCad 模块

add_library(EasyKiConverterKicad STATIC
    ExporterSymbol.cpp
    SymbolGraphicsGenerator.cpp
    ExporterFootprint.cpp
    FootprintGraphicsGenerator.cpp
    Exporter3DModel.cpp
    KicadSymbolParser.cpp
    KicadSymbolConverter.cpp
    KicadFootprintParser.cpp
    KicadFootprintParser.h
)

target_include_directories(EasyKiConverterKicad
    PUBLIC
        ${CMAKE_CURRENT_SOURCE_DIR}
        ${CMAKE_CURRENT_SOURCE_DIR}/../..
)

target_link_libraries(EasyKiConverterKicad
    PUBLIC
        Qt6::Core
        EasyKiConverterModels
        EasyKiConverterIR
        EasyKiConverterNetwork
        EasyKiConverterParser
        EasyKiConverterSafeUtils
        EasyKiConverterUtils
)
