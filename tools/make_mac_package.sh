#!/bin/bash

# Run this script in the top nanopb directory to create a binary package
# for Mac OS X users.

# Python packages: protobuf, grpcio-tools, pyinstaller, tree-sitter, tree-sitter-c

set -e
set -x

ARCH=$(uname -m)
case "$ARCH" in
  arm64|x86_64) ;;
  *)
    echo "Unsupported macOS architecture: $ARCH" >&2
    exit 1
    ;;
esac

VERSION=$(git describe --always)-macosx-$ARCH
if [[ "$VERSION" != nanopb* ]]; then
  VERSION="nanopb-0.0.0-$VERSION"
fi
DEST=dist/$VERSION

rm -rf $DEST
mkdir -p $DEST

# Export the files from newest commit
git archive HEAD | tar x -C $DEST

# Rebuild the Python .proto files and .pyc
( cd $DEST/generator; python3 nanopb_generator.py ||: )

# Package the Python libraries
( cd $DEST/generator; python3 -m PyInstaller --collect-all grpc_tools.grpc_version nanopb_generator.py )
( cd $DEST/generator; python3 -m PyInstaller --collect-all grpc_tools.grpc_version protoc  )
mv $DEST/generator/dist/nanopb_generator $DEST/generator-bin
cp $DEST/generator/dist/protoc/protoc $DEST/generator-bin

# Bundle the updater separately, including the licenses in the package metadata.
( cd $DEST/generator; python3 -m PyInstaller --onefile --distpath ../generator-bin \
    --copy-metadata tree-sitter --copy-metadata tree-sitter-c ../tools/nanopb_api_updater.py )

# Include Google's descriptor.proto and nanopb.proto
cp -pr $(python3 -c 'import grpc_tools, os.path; print(os.path.dirname(grpc_tools.__file__))')/_proto $DEST/generator-bin/grpc_tools/
cp -pr $DEST/generator/proto $DEST/generator-bin/proto

# Remove temp files
rm -rf $DEST/generator/dist $DEST/generator/build $DEST/generator/*.spec

# Make the nanopb generator available as a protoc plugin
cp $DEST/generator-bin/nanopb_generator $DEST/generator-bin/protoc-gen-nanopb

# Tar it all up
( cd dist; tar -czf $VERSION.tar.gz $VERSION )

