## Memory Allocator Implementation
A simple memory allocator implementation with benchmarking functionality to learn about memory management. 

If you wanted to compile this for whatever reason, you can compile it using ```g++ -std=c++17 -O2 -DBENCH malloc.cpp -o malloc```, then running the executable malloc with ```./malloc```.

## Resources
Of course, this wouldn't be possible without these resources:
- [Writing a Memory Allocator by Dmitry Soshinikov](https://dmitrysoshnikov.com/compilers/writing-a-memory-allocator)
- [Malloc is not magic by Alejandro Nadal](https://levelup.gitconnected.com/malloc-is-not-magic-implementing-my-own-memory-allocator-e0354e914402)
- [sbrk - Linux Man Page](https://linux.die.net/man/2/sbrk)
