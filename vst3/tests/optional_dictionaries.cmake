# Launch a fresh process for each layout. The working directory deliberately
# contains the full dictionaries, as an unrelated DAW directory might.
get_filename_component(parent "${program}" DIRECTORY)
get_filename_component(name "${program}" NAME)
foreach(mode rules partial)
    set(root "${parent}/test-dictionary-layout/${mode}")
    set(binary "${root}/Stimmverk.vst3/Contents/test-platform")
    file(MAKE_DIRECTORY "${binary}")
    file(COPY "${program}" DESTINATION "${binary}")
    if(mode STREQUAL rules)
        get_filename_component(frontend_name "${frontend}" NAME)
        file(COPY "${frontend}" DESTINATION "${binary}")
        execute_process(COMMAND "${binary}/${frontend_name}" --french-rules WORKING_DIRECTORY "${parent}"
                        COMMAND_ERROR_IS_FATAL ANY)
    endif()
    if(mode STREQUAL partial)
        file(MAKE_DIRECTORY "${root}/dictionaries")
        file(WRITE "${root}/dictionaries/german-base.tsv" "dreizehn\tA\t1\t0\t1\nbad\tX\t2\t0\t0\n")
        file(WRITE "${root}/dictionaries/german.tsv" "dreizehn\tall\tU\nbroken\tSV02\tINVALID\n")
    endif()
    execute_process(COMMAND "${binary}/${name}" "--${mode}" WORKING_DIRECTORY "${parent}"
                    COMMAND_ERROR_IS_FATAL ANY)
endforeach()
