#include "muehle_ecdh.h"

#include "mbedtls/ecdh.h"
#include "mbedtls/ecp.h"

bool mecdh_neu(mecdh_zufall_t zufall, uint8_t eigen[65], uint8_t geheim[32])
{
    mbedtls_ecp_group g;
    mbedtls_mpi d;
    mbedtls_ecp_point q;
    size_t n = 0;
    mbedtls_ecp_group_init(&g);
    mbedtls_mpi_init(&d);
    mbedtls_ecp_point_init(&q);
    const bool ok = !mbedtls_ecp_group_load(&g, MBEDTLS_ECP_DP_SECP256R1) && !mbedtls_ecdh_gen_public(&g, &d, &q, zufall, NULL) &&
                    !mbedtls_ecp_point_write_binary(&g, &q, MBEDTLS_ECP_PF_UNCOMPRESSED, &n, eigen, 65) && n == 65 &&
                    !mbedtls_mpi_write_binary(&d, geheim, 32);
    mbedtls_ecp_point_free(&q);
    mbedtls_mpi_free(&d);                          // überschreibt
    mbedtls_ecp_group_free(&g);
    return ok;
}

bool mecdh_gemeinsam(mecdh_zufall_t zufall, const uint8_t geheim[32], const uint8_t fremd[65], uint8_t aus[32])
{
    mbedtls_ecp_group g;
    mbedtls_mpi d, z;
    mbedtls_ecp_point q;
    mbedtls_ecp_group_init(&g);
    mbedtls_mpi_init(&d);
    mbedtls_mpi_init(&z);
    mbedtls_ecp_point_init(&q);
    const bool ok = fremd[0] == 4 && !mbedtls_ecp_group_load(&g, MBEDTLS_ECP_DP_SECP256R1) && !mbedtls_mpi_read_binary(&d, geheim, 32) &&
                    !mbedtls_ecp_point_read_binary(&g, &q, fremd, 65) && !mbedtls_ecp_check_pubkey(&g, &q) &&
                    !mbedtls_ecdh_compute_shared(&g, &z, &q, &d, zufall, NULL) && !mbedtls_mpi_write_binary(&z, aus, 32);
    mbedtls_ecp_point_free(&q);
    mbedtls_mpi_free(&z);
    mbedtls_mpi_free(&d);
    mbedtls_ecp_group_free(&g);
    return ok;
}
