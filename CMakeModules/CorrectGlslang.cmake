# glslang belongs to upstream, so corrections that are needed for shaders compiled as HLSL are made in copies of its
# files. This stops when a file changed, then the correction has to be looked at again.
# correct_glslang(FILE FROM TO [FROM TO]...)
function(correct_glslang FILE)
    set(ORIGINAL "${CMAKE_SOURCE_DIR}/src/External/glslang-WallpaperEngine/glslang/${FILE}")
    get_filename_component(NAME "${FILE}" NAME)
    get_filename_component(FOLDER "${ORIGINAL}" DIRECTORY)
    set(CORRECTED "${CMAKE_BINARY_DIR}/generated/glslang/${NAME}")
    set_property(DIRECTORY "${CMAKE_SOURCE_DIR}" APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS "${ORIGINAL}")

    file(READ "${ORIGINAL}" CODE)
    math(EXPR LAST "${ARGC} - 1")
    foreach(FROM RANGE 1 ${LAST} 2)
        math(EXPR TO "${FROM} + 1")
        string(FIND "${CODE}" "${ARGV${FROM}}" POSITION)
        if(POSITION EQUAL -1)
            message(FATAL_ERROR "${FILE} of glslang changed, see CMakeModules/CorrectGlslang.cmake")
        endif()
        string(REPLACE "${ARGV${FROM}}" "${ARGV${TO}}" CODE "${CODE}")
    endforeach()
    # only write it when it's different, or it's compiled again every time
    file(CONFIGURE OUTPUT "${CORRECTED}" CONTENT "${CODE}" @ONLY)

    foreach(TARGET glslang MachineIndependent)
        if(TARGET ${TARGET})
            get_target_property(SOURCES ${TARGET} SOURCES)
            if("${FILE}" IN_LIST SOURCES)
                list(REMOVE_ITEM SOURCES "${FILE}")
                set_property(TARGET ${TARGET} PROPERTY SOURCES ${SOURCES} "${CORRECTED}")
                target_include_directories(${TARGET} PRIVATE "${FOLDER}")
                return()
            endif()
        endif()
    endforeach()
    message(FATAL_ERROR "${FILE} isn't compiled by glslang anymore, see CMakeModules/CorrectGlslang.cmake")
endfunction()

# "int * 0.5" is calculated with floats, whatever comes first. And in "max(number, vector)" the number is what's
# converted, not the vector only because the number comes first. Of two vectors the shorter one decides.
correct_glslang(MachineIndependent/Intermediate.cpp
"    for (int nonConvArg = 0; nonConvArg < numArgs; ++nonConvArg) {
"
"    int shortest = 0;
    for (auto* arg : args) {
        const TType& type = arg->getAsTyped()->getType();
        if (type.isVector() && type.getVectorSize() > 1 && (shortest == 0 || type.getVectorSize() < shortest))
            shortest = type.getVectorSize();
    }

    for (int nonConvArg = 0; nonConvArg < numArgs; ++nonConvArg) {
        const TType& nonConvType = args[nonConvArg]->getAsTyped()->getType();
        if (shortest > 0 && ! nonConvType.isMatrix() && nonConvType.getVectorSize() != shortest)
            continue;

"
"    if (getSource() == EShSourceHlsl) {
        if (canImplicitlyPromote(type1, type0, op)) {"
"    if (getSource() == EShSourceHlsl) {
        if (type1 == EbtFloat && (type0 == EbtInt || type0 == EbtUint)) {
            res0 = type1;
            res1 = type1;
        } else if (canImplicitlyPromote(type1, type0, op)) {")

# a function that wants a number gets the first one of a vector, when there is no other function
correct_glslang(HLSL/hlslParseHelper.cpp
"    const auto convertible = [&]("
"    bool cutVectors = false;
    const auto convertible = [&]("
"            (from.isScalarOrVec1() && to.isMatrix())    ||
"
"            (from.isScalarOrVec1() && to.isMatrix())    ||
            (cutVectors && from.isVector() && to.isScalarOrVec1()) ||
"
"        bestMatch = selectFunction(candidateList, call, convertible, better, tie);
    }
"
"        bestMatch = selectFunction(candidateList, call, convertible, better, tie);
    }

    if (bestMatch == nullptr) {
        cutVectors = true;
        bestMatch = selectFunction(candidateList, call, convertible, better, tie);
    }
")
