include_directories(..)

add_library(t_common STATIC common.c common.h utf8.c allcolumns.c)

if(WIN32)
	set(add_tests)
else(WIN32)
	set(add_tests cbt ntlm)
endif(WIN32)

foreach(target t0001 t0002 t0003 t0004 t0005 t0006 t0007 t0008 dynamic1
    convert dataread utf8_1 utf8_2 utf8_3 numeric iconv_fread toodynamic
    readconf charconv nulls collations corrupt declarations portconf
    parsing freeze strftime log_elision convert_bounds convert_date tls sec_negotiate
    file_stream addrinfo2str spn bcp_row_size
    unexpected_rows ${add_tests})
	add_executable(t_${target} EXCLUDE_FROM_ALL ${target}.c)
	set_target_properties(t_${target} PROPERTIES OUTPUT_NAME ${target})
	target_link_libraries(t_${target} t_common tds_test_base tds
			      replacements tdsutils ${lib_NETWORK} ${lib_BASE})
	if(NOT ${target} STREQUAL "collations")
		add_test(NAME t_${target} WORKING_DIRECTORY ${CMAKE_CURRENT_BINARY_DIR} COMMAND t_${target})
	endif()
	add_dependencies(build_tests t_${target})
endforeach(target)
