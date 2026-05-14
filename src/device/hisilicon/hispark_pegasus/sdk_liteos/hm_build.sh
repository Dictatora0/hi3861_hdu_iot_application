#!/bin/bash
set -e
product_out_dir="$1"
win_compile="$2"
# prebuild #
cd ../../../../device/hisilicon/hispark_pegasus/sdk_liteos
CROOT=$(pwd)

OUTPUT_SRC_DIR=$CROOT/output/bin
OUTPUT_DST_DIR=$1

OHOS_LIBS_DIR=$CROOT/ohos/libs

rm $OHOS_LIBS_DIR -rf

mkdir -p $OHOS_LIBS_DIR

# Copy only libraries that are present in the current GN build graph.
# This avoids linking stale *.a leftovers from previous feature sets.
NINJA_FILE=$OUTPUT_DST_DIR/build.ninja
COPIED_COUNT=0
if [ -f "$NINJA_FILE" ]; then
    grep -E '^[[:space:]]+\./libs/lib[^[:space:]]+\.a([[:space:]]+\$)?[[:space:]]*$' "$NINJA_FILE" \
    | sed -E 's/^[[:space:]]+\.\/libs\///' \
    | sed -E 's/[[:space:]]+\$?[[:space:]]*$//' \
    | tr -d '\r' \
    | sort -u > $OHOS_LIBS_DIR/.ohos_lib_list

    while IFS= read -r libname
    do
        if [ -z "$libname" ]; then
            continue
        fi
        if [ -f "$OUTPUT_DST_DIR/libs/$libname" ]; then
            cp "$OUTPUT_DST_DIR/libs/$libname" "$OHOS_LIBS_DIR"
            COPIED_COUNT=$((COPIED_COUNT + 1))
        fi
    done < $OHOS_LIBS_DIR/.ohos_lib_list
fi

if [ "$COPIED_COUNT" -eq 0 ]; then
    find $OUTPUT_DST_DIR/libs/ -name '*.a' -exec cp "{}" $OHOS_LIBS_DIR  \;
fi

find $CROOT/3rd_sdk/ -name '*.a' -exec cp "{}" $OHOS_LIBS_DIR  \;

# patch win compile#
if [ "$win_compile" = "win" ]; then
    cp -rvf $CROOT/build/win_scripts/* $CROOT/
fi

# build #
./build.sh wifiiot_app

# after build #
if [ ! -d $OUTPUT_DST_DIR ]; then
   mkdir $OUTPUT_DST_DIR
fi
cp $OUTPUT_SRC_DIR/* $OUTPUT_DST_DIR/ -rf
