/* SPDX-License-Identifier: AGPL-3.0-or-later */
#include "dw/stun.h"
#include "dwtest.h"

/* Risposta d'esempio IPv4 di RFC 5769, paragrafo 2.2: 192.0.2.1 porta 32853, con
 * SOFTWARE, MESSAGE-INTEGRITY e FINGERPRINT (verificati a parte con HMAC-SHA1 e CRC32;
 * il nostro parser non li controlla). */
static const uint8_t k_rfc5769_resp[] = {
	0x01, 0x01, 0x00, 0x3c, 0x21, 0x12, 0xa4, 0x42, 0xb7, 0xe7, 0xa7, 0x01, 0xbc, 0x34,
	0xd6, 0x86, 0xfa, 0x87, 0xdf, 0xae, 0x80, 0x22, 0x00, 0x0b, 0x74, 0x65, 0x73, 0x74,
	0x20, 0x76, 0x65, 0x63, 0x74, 0x6f, 0x72, 0x20, 0x00, 0x20, 0x00, 0x08, 0x00, 0x01,
	0xa1, 0x47, 0xe1, 0x12, 0xa6, 0x43, 0x00, 0x08, 0x00, 0x14, 0x2b, 0x91, 0xf5, 0x99,
	0xfd, 0x9e, 0x90, 0xc3, 0x8c, 0x74, 0x89, 0xf9, 0x2a, 0xf9, 0xba, 0x53, 0xf0, 0x6b,
	0xe7, 0xd7, 0x80, 0x28, 0x00, 0x04, 0xc0, 0x7d, 0x4c, 0x96,
};

static const uint8_t k_tid[DW_STUN_TID_SIZE] = {1, 2, 3, 4, 5, 6, 7, 8, 9, 10, 11, 12};

/* Messaggio con intestazione STUN e gli attributi dati. */
static size_t make_msg(uint8_t *out, uint16_t type, const uint8_t *attrs, size_t alen)
{
	out[0] = (uint8_t)(type >> 8);
	out[1] = (uint8_t)type;
	out[2] = (uint8_t)(alen >> 8);
	out[3] = (uint8_t)alen;
	out[4] = 0x21;
	out[5] = 0x12;
	out[6] = 0xA4;
	out[7] = 0x42;
	memcpy(out + 8, k_tid, DW_STUN_TID_SIZE);
	memcpy(out + 20, attrs, alen);
	return 20 + alen;
}

TEST(test_stun_build)
{
	uint8_t b[32];
	CHECK(dw_stun_build_binding_request(k_tid, b, sizeof(b)) == DW_STUN_HEADER_SIZE);
	CHECK(b[0] == 0x00 && b[1] == 0x01 && b[2] == 0x00 && b[3] == 0x00);
	CHECK(b[4] == 0x21 && b[5] == 0x12 && b[6] == 0xA4 && b[7] == 0x42);
	CHECK(memcmp(b + 8, k_tid, DW_STUN_TID_SIZE) == 0);
	CHECK(dw_stun_build_binding_request(k_tid, b, 19) == 0);
	dw_stun_message m;
	CHECK(dw_stun_parse(b, DW_STUN_HEADER_SIZE, &m) == DW_OK);
	CHECK(m.type == DW_STUN_BINDING_REQUEST && !m.has_mapped && m.error_code == 0);
}

TEST(test_stun_parse_rfc5769)
{
	dw_stun_message m;
	CHECK(dw_stun_parse(k_rfc5769_resp, sizeof(k_rfc5769_resp), &m) == DW_OK);
	CHECK(m.type == DW_STUN_BINDING_SUCCESS);
	CHECK(m.tid[0] == 0xb7 && m.tid[11] == 0xae);
	CHECK(m.has_mapped && m.from_xor);
	CHECK(m.mapped_ip == 0xC0000201u); /* 192.0.2.1 */
	CHECK(m.mapped_port == 32853);
	/* troncato: la lunghezza dichiarata supera i byte ricevuti */
	CHECK(dw_stun_parse(k_rfc5769_resp, sizeof(k_rfc5769_resp) - 4, &m) == DW_ERR_PARSE);
}

TEST(test_stun_parse_variants)
{
	uint8_t msg[128];
	dw_stun_message m;
	size_t n;

	/* solo MAPPED-ADDRESS (server vecchi): 203.0.113.5 porta 4660 */
	static const uint8_t mapped[] = {0x00, 0x01, 0x00, 0x08, 0x00, 0x01, 0x12, 0x34, 203, 0, 113, 5};
	n = make_msg(msg, DW_STUN_BINDING_SUCCESS, mapped, sizeof(mapped));
	CHECK(dw_stun_parse(msg, n, &m) == DW_OK);
	CHECK(m.has_mapped && !m.from_xor && m.mapped_ip == 0xCB007105u && m.mapped_port == 0x1234);

	/* XOR-MAPPED-ADDRESS vince su MAPPED-ADDRESS, in qualsiasi ordine */
	static const uint8_t both[] = {
		0x00, 0x01, 0x00, 0x08, 0x00, 0x01, 0x00, 0x01, 10, 0, 0, 1,                  /* MAPPED */
		0x00, 0x20, 0x00, 0x08, 0x00, 0x01, 0xa1, 0x47, 0xe1, 0x12, 0xa6, 0x43,       /* XOR */
		0x00, 0x01, 0x00, 0x08, 0x00, 0x01, 0x00, 0x02, 10, 0, 0, 2,                  /* MAPPED */
	};
	n = make_msg(msg, DW_STUN_BINDING_SUCCESS, both, sizeof(both));
	CHECK(dw_stun_parse(msg, n, &m) == DW_OK);
	CHECK(m.from_xor && m.mapped_ip == 0xC0000201u && m.mapped_port == 32853);

	/* IPv6 ignorato; attributo sconosciuto di lunghezza dispari saltato con il padding */
	static const uint8_t v6[] = {
		0x80, 0x22, 0x00, 0x05, 'a', 'b', 'c', 'd', 'e', 0, 0, 0,
		0x00, 0x20, 0x00, 0x14, 0x00, 0x02, 0x00, 0x00, 1, 2, 3, 4, 5, 6, 7, 8, 9, 10, 11, 12, 13, 14, 15, 16,
	};
	n = make_msg(msg, DW_STUN_BINDING_SUCCESS, v6, sizeof(v6));
	CHECK(dw_stun_parse(msg, n, &m) == DW_OK);
	CHECK(!m.has_mapped);

	/* risposta di errore 400 "Bad Request" */
	static const uint8_t err[] = {0x00, 0x09, 0x00, 0x0f, 0x00, 0x00, 0x04, 0x00,
	                              'B', 'a', 'd', ' ', 'R', 'e', 'q', 'u', 'e', 's', 't', 0};
	n = make_msg(msg, DW_STUN_BINDING_ERROR, err, sizeof(err));
	CHECK(dw_stun_parse(msg, n, &m) == DW_OK);
	CHECK(m.type == DW_STUN_BINDING_ERROR && m.error_code == 400);

	/* messaggi non validi */
	n = make_msg(msg, DW_STUN_BINDING_SUCCESS, mapped, sizeof(mapped));
	msg[4] = 0x00; /* cookie sbagliato */
	CHECK(dw_stun_parse(msg, n, &m) == DW_ERR_PARSE);
	n = make_msg(msg, 0xC101, mapped, sizeof(mapped)); /* bit alti del tipo */
	CHECK(dw_stun_parse(msg, n, &m) == DW_ERR_PARSE);
	n = make_msg(msg, DW_STUN_BINDING_SUCCESS, mapped, sizeof(mapped));
	msg[3] = 0x0a; /* lunghezza non multipla di 4 */
	CHECK(dw_stun_parse(msg, n, &m) == DW_ERR_PARSE);
	static const uint8_t overflow[] = {0x00, 0x20, 0x00, 0x10, 0x00, 0x01, 0x00, 0x00, 1, 2, 3, 4};
	n = make_msg(msg, DW_STUN_BINDING_SUCCESS, overflow, sizeof(overflow));
	CHECK(dw_stun_parse(msg, n, &m) == DW_ERR_PARSE); /* attributo oltre la fine */
	CHECK(dw_stun_parse(msg, 19, &m) == DW_ERR_PARSE);
}

TEST(test_ip_class)
{
	CHECK(dw_ipv4_class(0x0A000001u) == DW_IP_PRIVATE);   /* 10.0.0.1 */
	CHECK(dw_ipv4_class(0xAC100001u) == DW_IP_PRIVATE);   /* 172.16.0.1 */
	CHECK(dw_ipv4_class(0xAC1FFFFFu) == DW_IP_PRIVATE);   /* 172.31.255.255 */
	CHECK(dw_ipv4_class(0xAC200001u) == DW_IP_PUBLIC);    /* 172.32.0.1 */
	CHECK(dw_ipv4_class(0xC0A80101u) == DW_IP_PRIVATE);   /* 192.168.1.1 */
	CHECK(dw_ipv4_class(0x64400000u) == DW_IP_CGNAT);     /* 100.64.0.0 */
	CHECK(dw_ipv4_class(0x647FFFFFu) == DW_IP_CGNAT);     /* 100.127.255.255 */
	CHECK(dw_ipv4_class(0x643FFFFFu) == DW_IP_PUBLIC);    /* 100.63.255.255 */
	CHECK(dw_ipv4_class(0x64800000u) == DW_IP_PUBLIC);    /* 100.128.0.0 */
	CHECK(dw_ipv4_class(0x7F000001u) == DW_IP_LOOPBACK);
	CHECK(dw_ipv4_class(0xA9FE0101u) == DW_IP_LINK_LOCAL);
	CHECK(dw_ipv4_class(0x00000000u) == DW_IP_SPECIAL);
	CHECK(dw_ipv4_class(0xE0000001u) == DW_IP_SPECIAL);   /* multicast */
	CHECK(dw_ipv4_class(0xC0000201u) == DW_IP_PUBLIC);
	char s[24];
	dw_ipv4_prefix2(0x5D2D0102u, s, sizeof(s));
	CHECK_STR(s, "93.45.x.x");
}

static void set_map(dw_nat_probe *p, int i, int j, uint32_t ip, uint16_t port)
{
	p->map[i][j].ok = true;
	p->map[i][j].ip = ip;
	p->map[i][j].port = port;
}

TEST(test_nat_classify)
{
	const uint32_t lan = 0xC0A8010Au, pub = 0x5D2D0102u, pub2 = 0x5D2D0103u;
	dw_nat_probe p;
	dw_nat_result r;

	/* facile: stessa porta (conservata) verso entrambi i server */
	memset(&p, 0, sizeof(p));
	p.local_ip = lan;
	p.local_port[0] = 50000;
	p.local_port[1] = 50001;
	set_map(&p, 0, 0, pub, 50000);
	set_map(&p, 0, 1, pub, 50000);
	set_map(&p, 1, 0, pub, 50001);
	set_map(&p, 1, 1, pub, 50001);
	dw_nat_classify(&p, &r);
	CHECK(r.type == DW_NAT_EASY && r.responses == 4 && r.preserved == 4 && !r.multiple_ips);
	CHECK(r.public_ip == pub && r.delta_known[0] && r.port_delta[0] == 0);

	/* simmetrico con porte in sequenza */
	set_map(&p, 0, 0, pub, 61000);
	set_map(&p, 0, 1, pub, 61001);
	set_map(&p, 1, 0, pub, 61002);
	set_map(&p, 1, 1, pub, 61003);
	dw_nat_classify(&p, &r);
	CHECK(r.type == DW_NAT_SYMMETRIC && r.sequential && r.preserved == 0);
	CHECK(r.port_delta[0] == 1 && r.port_delta[1] == 1);

	/* simmetrico con porte casuali */
	set_map(&p, 0, 1, pub, 12345);
	set_map(&p, 1, 1, pub, 5000);
	dw_nat_classify(&p, &r);
	CHECK(r.type == DW_NAT_SYMMETRIC && !r.sequential);
	CHECK(r.port_delta[0] == 12345 - 61000);

	/* indirizzo pubblico diverso per destinazione */
	set_map(&p, 0, 0, pub, 50000);
	set_map(&p, 0, 1, pub2, 50000);
	set_map(&p, 1, 0, pub, 50001);
	set_map(&p, 1, 1, pub2, 50001);
	dw_nat_classify(&p, &r);
	CHECK(r.type == DW_NAT_SYMMETRIC && r.multiple_ips && !r.sequential);

	/* incerto: una porta facile, l'altra no */
	set_map(&p, 0, 1, pub, 50000);
	set_map(&p, 1, 1, pub, 50999);
	dw_nat_classify(&p, &r);
	CHECK(r.type == DW_NAT_INCONSISTENT);

	/* un solo server: non si decide */
	memset(&p, 0, sizeof(p));
	p.local_ip = lan;
	p.local_port[0] = 50000;
	p.local_port[1] = 50001;
	set_map(&p, 0, 0, pub, 50000);
	set_map(&p, 1, 0, pub, 50001);
	dw_nat_classify(&p, &r);
	CHECK(r.type == DW_NAT_UNKNOWN && r.responses == 2 && !r.delta_known[0]);

	/* nessuna risposta */
	memset(&p, 0, sizeof(p));
	p.local_ip = lan;
	dw_nat_classify(&p, &r);
	CHECK(r.type == DW_NAT_BLOCKED && r.responses == 0 && r.public_ip == 0);

	/* nessun NAT: indirizzo e porte pubblici = locali */
	memset(&p, 0, sizeof(p));
	p.local_ip = pub;
	p.local_port[0] = 40000;
	p.local_port[1] = 40001;
	set_map(&p, 0, 0, pub, 40000);
	set_map(&p, 0, 1, pub, 40000);
	set_map(&p, 1, 0, pub, 40001);
	set_map(&p, 1, 1, pub, 40001);
	dw_nat_classify(&p, &r);
	CHECK(r.type == DW_NAT_NONE);
}
