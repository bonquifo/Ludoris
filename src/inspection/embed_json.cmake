# Usage: cmake -DINPUT=<file> -DOUTPUT=<cpp> -DSYMBOL=<name> -P embed_json.cmake
# Embeds a text file as `const char* const ludoris::inspection::<SYMBOL>`.
file(READ "${INPUT}" content)
string(LENGTH "${content}" total)
get_filename_component(_name "${INPUT}" NAME)
set(out "// Generated from ${_name}. Do not edit.\nnamespace ludoris::inspection {\nextern const char* const ${SYMBOL};\nconst char* const ${SYMBOL} =\n")
set(pos 0)
while(pos LESS total)
  string(SUBSTRING "${content}" ${pos} 6000 chunk)
  string(APPEND out "R\"LUDORIS_EMBED(${chunk})LUDORIS_EMBED\"\n")
  math(EXPR pos "${pos} + 6000")
endwhile()
string(APPEND out ";\n}  // namespace ludoris::inspection\n")
file(WRITE "${OUTPUT}" "${out}")
