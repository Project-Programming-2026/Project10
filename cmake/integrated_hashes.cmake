# cmake -P integrated_hashes.cmake -- <input>...
file(WRITE "hashes.txt" "")
math(EXPR last "${CMAKE_ARGC} - 1")
foreach(index RANGE 4 ${last})
  file(SHA256 "${CMAKE_ARGV${index}}" hash)
  file(APPEND "hashes.txt" "${hash}\n")
endforeach()
