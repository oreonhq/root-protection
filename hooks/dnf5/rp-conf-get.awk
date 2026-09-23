#!/usr/bin/awk -f
function trim(s) {
  sub(/^[ \t\r]+/, "", s)
  sub(/[ \t\r]+$/, "", s)
  return s
}
BEGIN {
  want_sec = ARGV[1]; want_key = ARGV[2]
  ARGV[1] = ""; ARGV[2] = ""
  insec = 0
}
{
  line = trim($0)
  if (line == "" || substr(line, 1, 1) == "#") next
  if (substr(line, 1, 1) == "[") {
    name = line
    sub(/^\[/, "", name)
    sub(/\].*$/, "", name)
    insec = (trim(name) == want_sec)
    next
  }
  if (!insec) next
  eq = index(line, "=")
  if (eq == 0) next
  key = trim(substr(line, 1, eq - 1))
  if (key != want_key) next
  val = trim(substr(line, eq + 1))
  q = substr(val, 1, 1)
  if (q == "\"" || q == "'") {
    rest = substr(val, 2)
    end = index(rest, q)
    val = (end > 0) ? substr(rest, 1, end - 1) : rest
  } else {
    sub(/[ \t]*#.*$/, "", val)
    val = trim(val)
  }
  print val
  exit
}
