run:
    mkdir -p build/
    musl-gcc -std=c11 -O2 -Wall -Wextra -Wpedantic -Werror \
    -static src/main.c -o build/bem

test: run
    sh test/run.sh

clean: 
    rm -rf build/
