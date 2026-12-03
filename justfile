build: build-x86_64

build-x86_64:
    mkdir -p build/
    zig cc -target x86_64-linux-musl \
        -std=c11 -Oz -flto -s \
        -Wall -Wextra -Wpedantic -Werror \
        -ffunction-sections -fdata-sections \
        -fno-unwind-tables \
        -fno-asynchronous-unwind-tables \
        -fno-stack-protector \
        -fomit-frame-pointer \
        -fvisibility=hidden \
        -fno-ident \
        -Wl,--gc-sections \
        -Wl,--strip-all \
        -Wl,--build-id=none \
        -Wl,-z,norelro \
        -static \
        src/error.c src/main.c src/lexer.c src/keyword.c src/parser.c src/func.c src/out.c src/read.c -o build/x86_64-bem
    upx --ultra-brute --lzma build/x86_64-bem


build-aarch64:
    mkdir -p build/
    zig cc -target aarch64-linux-musl \
        -std=c11 -Oz -flto -s \
        -Wall -Wextra -Wpedantic -Werror \
        -ffunction-sections -fdata-sections \
        -fno-unwind-tables \
        -fno-asynchronous-unwind-tables \
        -fno-stack-protector \
        -fomit-frame-pointer \
        -fvisibility=hidden \
        -fno-ident \
        -Wl,--gc-sections \
        -Wl,--strip-all \
        -Wl,--build-id=none \
        -Wl,-z,norelro \
        -static \
        src/error.c src/main.c src/lexer.c src/keyword.c src/parser.c src/func.c src/out.c src/read.c -o build/aarch64-bem
    upx --ultra-brute --lzma build/aarch64-bem

clean:
    rm -rf build/

