#!/bin/bash
QUOTES=(
"Imagination is more important than knowledge. - A.Einstein"
"I have not failed. I have just found 10000 ways that won't work. - T.Edison"
"The important thing is not to stop questioning. - A.Einstein"
"Any sufficiently advanced technology is indistinguishable from magic. - A.C.Clarke"
"Somewhere, something incredible is waiting to be known. - C.Sagan"
"The best way to predict the future is to invent it. - A.Kay"
"Per aspera ad astra. - Seneca"
)
echo "${QUOTES[$((RANDOM % ${#QUOTES[@]}))]}"
