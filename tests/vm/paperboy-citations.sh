#!/bin/sh
# SPDX-License-Identifier: MIT
# SPDX-FileCopyrightText: 2026 SEN Labs e.U.
#
# The citations of a PDF, worked out by Paperboy for the SEN server (PaperboyCitationTest.cpp). Needs the build of Paperboy ($PAPERBOY, default in the scratch tree), the papers ontology of the
# source tree of sen-oni ($ONI, installed for the test: the type Citation names Paperboy as its application and is lazy) and the PDF ($PDF: tests/data/refs-acm-de.pdf of Paperboy, made by make-pdf.py).
# The test of the Reference of an enriched paper needs the network and the PDF of a paper with a DOI ($PAPER_PDF, default $TEST_DIR/citations/p3.pdf), else it says so and passes.
# The installed ontologies are brought back at the end (sen_oni --update --force). Started by run.sh.
TEST_DIR=${TEST_DIR:-/Develop/test}
SERVER=${SERVER:-/Develop/SEN/sen-core/bin/sen_server}
SRC=${SRC:-/Develop/SEN/sen-core/tests/vm}
PAPERBOY=${PAPERBOY:-/Develop/scratch/sensei/plugins/paperboy/bin/SenPaperboy}
ONI=${ONI:-/Develop/scratch/sen-oni}
export PDF=${PDF:-$TEST_DIR/citations/refs-acm-de.pdf}
HEADERS=/boot/home/config/non-packaged/develop/headers
OUT=${OUT:-/tmp/sen-pbcite.out}
DONE=${DONE:-/tmp/sen-pbcite.done}
rm -f "$DONE" "$OUT"
export TEST_DIR PAPERBOY

{
launch_roster stop x-vnd.sen-labs.sen-server > /dev/null 2>&1
for p in $(ps | grep "[s]en_server" | awk '{print $(NF-3)}'); do kill -9 $p; done
sleep 2

echo "== building the test"
g++ -std=c++20 -Wall -Wno-multichar -I$HEADERS -I${SENTO_TESTS:-/Develop/SEN/sento/tests} -o /tmp/paperboy-citation-test $SRC/PaperboyCitationTest.cpp $SRC/../../src/relations/RelationSets.cpp -lbe -lpthread 2>&1 | grep -E "error|Error" | head -20
[ -x /tmp/paperboy-citation-test ] || { echo "FAIL the test did not compile"; touch "$DONE"; exit 1; }

echo "== the papers ontology of the source tree, Paperboy as the application of Citation"
sen_oni install "$ONI/ontologies/books" 2>&1 | tail -1
sen_oni install "$ONI/ontologies/papers" 2>&1 | tail -3
mimeset -a -f "$PAPERBOY" > /dev/null 2>&1
/boot/system/bin/catattr -d SEN:REL:CONFIG /boot/home/config/settings/mime_db/relation/x-vnd.sen-labs.relation.citation 2>&1 | head -3

SEN_LOG_LEVEL=debug $SERVER > /tmp/sen_server.log 2>&1 &
sleep 4

echo "== citation tests"
/tmp/paperboy-citation-test
echo "exit $?"

for p in $(ps | grep "[s]en_server" | awk '{print $(NF-3)}'); do kill -9 $p; done
sen_oni --update --force > /dev/null 2>&1
launch_roster start x-vnd.sen-labs.sen-server > /dev/null 2>&1
} > "$OUT" 2>&1
touch "$DONE"
