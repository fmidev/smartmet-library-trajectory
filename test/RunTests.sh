#!/bin/bash
# Run qdtrajectory for each case in cases.txt and compare with the expected output
# (standard output, or the error message for cases named error_*)

DATA=/usr/share/smartmet/test/data/ecpainepinta/200809090714_ecmwf_skandinavia_painepinta240h.sqd

if [ -x ../qdtrajectory ]; then
    PROGRAM=../qdtrajectory
    TEMPLATES=../tmpl
    export LD_LIBRARY_PATH=..${LD_LIBRARY_PATH:+:$LD_LIBRARY_PATH}
else
    PROGRAM=qdtrajectory
    TEMPLATES=/usr/share/smartmet/trajectory
fi

mkdir -p failures
rm -f failures/*

ok=0
failed=0
while IFS='|' read -r name args data; do
    name=$(echo $name)
    data=$(echo $data)
    [[ -z "$name" || "$name" == \#* ]] && continue
    result=failures/$name
    printf "%-40s" "$name"
    # timeout: a failing case must not hang the suite
    timeout 30 $PROGRAM -q ${data:-$DATA} --templatedir $TEMPLATES $args > $result 2> $result.stderr
    code=$?
    # kmz and kmzx are gzipped, compare the uncompressed output
    if [[ "$name" == *kmz* && $code -eq 0 ]]; then
        gzip -dc < $result > $result.kml && mv $result.kml $result
    fi
    if [[ "$name" == error_* ]]; then
        # Cases named error_* must fail with exit code 1, the error message is the expected output
        if [ $code -eq 1 ] && cmp -s output/$name $result.stderr; then
            echo "OK"
            rm -f $result $result.stderr
            ok=$((ok+1))
        else
            echo "FAIL (exit code $code)"
            diff output/$name $result.stderr | head -10
            failed=$((failed+1))
        fi
    elif [ $code -ne 0 ]; then
        echo "FAIL (exit code $code)"
        cat $result.stderr
        failed=$((failed+1))
    elif [ ! -f output/$name ]; then
        echo "FAIL (output/$name missing)"
        failed=$((failed+1))
    elif cmp -s output/$name $result; then
        echo "OK"
        rm -f $result $result.stderr
        ok=$((ok+1))
    else
        echo "FAIL"
        diff output/$name $result | head -10
        failed=$((failed+1))
    fi
done < cases.txt

echo
echo "$ok passed, $failed failed"
[ $failed -eq 0 ]
