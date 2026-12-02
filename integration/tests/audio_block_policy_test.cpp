#include "AudioBlockPolicy.hpp"
#include <iostream>
#define CHECK(x) do { if (!(x)) { std::cerr << "FAIL line " << __LINE__ << '\n'; return 1; } } while (0)
int main() {
    constexpr std::size_t block = 128;
    std::size_t prime = 2 * block;
    CHECK(!rvc::consumeConvertedBlock(block,0,prime));
    CHECK(prime==2*block);
    CHECK(!rvc::consumeConvertedBlock(block,block,prime));
    CHECK(!rvc::consumeConvertedBlock(block,block,prime));
    CHECK(prime==0);
    CHECK(rvc::consumeConvertedBlock(block,block,prime));
    CHECK(!rvc::consumeConvertedBlock(block,0,prime));
    CHECK(!rvc::consumeConvertedBlock(block,block-1,prime));
    CHECK(rvc::consumeConvertedBlock(block,block,prime));
    CHECK(!rvc::consumeConvertedBlock(0,0,prime));
    prime=17;
    CHECK(!rvc::consumeConvertedBlock(block,block,prime));
    CHECK(prime==0);
    CHECK(rvc::consumeConvertedBlock(block,block,prime));
    prime=2*block; // new model generation
    CHECK(!rvc::consumeConvertedBlock(block,32,prime));
    CHECK(prime==2*block-32);
    std::cout << "Audio block policy: priming, full blocks, underrun, recovery, generation reset passed\n";
}
