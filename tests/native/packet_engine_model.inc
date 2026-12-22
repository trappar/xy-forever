// packet_engine.cpp's way to the registers, over packet_engine_test.cpp's model
typedef ::Port Port;
Port reg(U32 at) { return Port{at}; }
void put(U32 at, U32 value) { ::model_put(at, value); }
U32 read(U32 at) { return ::model_get(at); }
U32 get(U32 at) { return ::model_get(at); }
