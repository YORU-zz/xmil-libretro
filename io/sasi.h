/* SASI hard-disk interface for the X1turbo SASI-IF -
   HDD driver layer, TapeOS project. See sasi.c for the model. */

#ifdef __cplusplus
extern "C" {
#endif

void IOOUTCALL sasi_o(UINT port, REG8 dat);
REG8 IOINPCALL sasi_i(UINT port);

void sasi_reset(void);

#ifdef __cplusplus
}
#endif
