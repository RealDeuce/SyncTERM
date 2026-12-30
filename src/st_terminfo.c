/* SyncTERM terminfo source emitted by the -T command-line action. */

/*
 * Copyright (c) 2026 Stephen Hurd
 * SPDX-License-Identifier: BSD-2-Clause
 */

#include <stddef.h>

#include "st_terminfo.h"

static const char *const parts[] = {
    "\n# terminfo database entry for SyncTERM\n",
    "# compile with tic -x to include extended capabilities\n",
    "syncterm|SyncTERM ANSI-BBS,\n",
    "\tam,bce,mir,msgr,AX,\n",
    "\tit#8,colors#8,pairs#64,U8#1,\n",
    "\tacsc=}\\234|\\330{\\343+\\020\\,\\021l\\332m\\300k\\277j\\331u\\264t\\303v\\301w\\302q\\304x\\263n\\305`^Da\\260f\\370g\\361~\\371.^Y-^Xh\\261i^U0\\333y\\363z\\362,\n",
    "\tcbt=\\E[Z,bel=^G,cr=^M,csr=\\E[%i%p1%d;%p2%dr,tbc=\\E[3g,\n",
    "\tmgc=\\E[?69h\\E[s\\E[?69l,clear=\\E[2J,el1=\\E[1K,\n",
    "\tel=\\E[K,ed=\\E[J,hpa=\\E[%i%p1%dG,vpa=\\E[%i%p1%dd,\n",
    "\tcup=\\E[%i%p1%d;%p2%dH,cud1=^J,home=\\E[H,\n",
    "\tcivis=\\E[?25l,cub1=\\E[D,cnorm=\\E[3 q\\E[?25h,cvvis=\\E[1 q\\E[?25h,\n",
    "\tcuf1=\\E[C,ll=\\E[65535H,cuu1=\\E[A,\n",
    "\tdch1=\\E[P,dl1=\\E[M,smam=\\E[?7h,blink=\\E[5m,bold=\\E[1m,\n",
    "\tech=\\E[%p1%dX,rmam=\\E[?7l,sgr0=\\E[m,is1=\\Ec,ich1=\\E[@,il1=\\E[L,kbs=^H,\n",
    "\tkcbt=\\E[Z,kdch1=\\177,kcud1=\\E[B,kend=\\E[K,khome=\\E[H,kich1=\\E[@,\n",
    "\tkf1=\\E[11~,kf2=\\E[12~,\n",
    "\tkf3=\\E[13~,kf4=\\E[14~,kf5=\\E[15~,kf6=\\E[17~,kf7=\\E[18~,kf8=\\E[19~,\n",
    "\tkf9=\\E[20~,kf10=\\E[21~,kf11=\\E[23~,kf12=\\E[24~,kcub1=\\E[D,knp=\\E[U,\n",
    "\tkf13=\\E[11;2~,kf14=\\E[12;2~,kf15=\\E[13;2~,kf16=\\E[14;2~,\n",
    "\tkf17=\\E[15;2~,kf18=\\E[17;2~,kf19=\\E[18;2~,kf20=\\E[19;2~,\n",
    "\tkf21=\\E[20;2~,kf22=\\E[21;2~,kf23=\\E[23;2~,kf24=\\E[24;2~,\n",
    "\tkf25=\\E[11;5~,kf26=\\E[12;5~,kf27=\\E[13;5~,kf28=\\E[14;5~,\n",
    "\tkf29=\\E[15;5~,kf30=\\E[17;5~,kf31=\\E[18;5~,kf32=\\E[19;5~,\n",
    "\tkf33=\\E[20;5~,kf34=\\E[21;5~,kf35=\\E[23;5~,kf36=\\E[24;5~,\n",
    /* Alt-F4 closes the application, so leave kf52 unassigned. */
    "\tkf49=\\E[11;3~,kf50=\\E[12;3~,kf51=\\E[13;3~,\n",
    "\tkf53=\\E[15;3~,kf54=\\E[17;3~,kf55=\\E[18;3~,kf56=\\E[19;3~,\n",
    "\tkf57=\\E[20;3~,kf58=\\E[21;3~,kf59=\\E[23;3~,kf60=\\E[24;3~,\n",
    "\tkpp=\\E[V,kcuf1=\\E[C,kcuu1=\\E[A,nel=^M^J,dch=\\E[%p1%dP,dl=\\E[%p1%dM,\n",
    "\tcud=\\E[%p1%dB,ich=\\E[%p1%d@,indn=\\E[%p1%dS,il=\\E[%p1%dL,cub=\\E[%p1%dD,\n",
    "\tcuf=\\E[%p1%dC,rin=\\E[%p1%dT,cuu=\\E[%p1%dA,rep=%p1%c\\E[%p2%{1}%-%db,\n",
    "\trs1=\\Ec,rc=\\E[u,sc=\\E[s,ind=\\n,ri=\\EM,\n",
    "\tsmir=\\E[4h,rmir=\\E[4l,rev=\\E[7m,invis=\\E[8m,\n",
    "\tsgr=\\E[0%?%p1%p6%|%t;1%;%?%p4%t;5%;%?%p1%p3%|%t;7%;%?%p7%t;8%;m,\n",
    "\tsmglp=\\E[?69h\\E[%{1}%p1%+%d;0s\\E[?69l,smgrp=\\E[?69h\\E[0;%{1}%p1%+%ds\\E[?69l,\n",
    "\thts=\\EH,ht=\t,setab=\\E[4%p1%dm,setaf=\\E[3%p1%dm,\n",
    "\tsmglr=\\E[?69h\\E[%i%p1%d;%p2%ds\\E[?69l,smso=\\E[1;7m,rmso=\\E[22;27m,\n",
    "\top=\\E[39;49m,u6=\\E[%i%d;%dR,u7=\\E[6n,\n",
    "\tu8=\\E[=67;84;101;114;109;%[;0123456789]c,u9=\\E[c,\n",
    "\tsmgtb=\\E[%i%p1%d;%p2%dr,\n",
    "\tSe=\\E[3 q,Ss=\\E[%p1%d q,\n",
    "\tBD=\\E[?2004l,BE=\\E[?2004h,PE=\\E[201~,PS=\\E[200~,\n",
    "syncterm-bitmap|SyncTERM in Bitmap Mode,\n",
    /* setaf/setab take palette indices. RGB would advertise packed values. */
    "\tccc,Tc,oc=\\E]104\\E\\\\,\n",
    "\tsetrgbf=\\E[38;2;%p1%d;%p2%d;%p3%dm,setrgbb=\\E[48;2;%p1%d;%p2%d;%p3%dm,\n",
    "\tkmous=\\E[<,XM=\\E[?1006;1000%?%p1%{1}%=%th%el%;,\n",
    "\tSync=\\E[?2026%?%p1%{1}%=%th%el%;,\n",
    "\tcolors#256,pairs#65535,\n",
    "\tdim=\\E[2m,norm=\\E[22m,blink2=\\E[6m,\n",
    "\tsmul=\\E[4m,smul2=\\E[21m,rmul=\\E[24m,\n",
    "\tsmxx=\\E[9m,rmxx=\\E[29m,ethlm=\\E[53m,Smol=\\E[53m,Rmol=\\E[55m,\n",
    "\tsgr=\\E[0%?%p1%p6%|%t;1%;%?%p5%t;2%;%?%p2%t;4%;%?%p4%t;5%;%?%p1%p3%|%t;7%;%?%p7%t;8%;m,\n",
    "\tinitc=\\E]4;%p1%d;rgb\\:%p2%{255}%*%{1000}%/%2.2X/%p3%{255}%*%{1000}%/%2.2X/%p4%{255}%*%{1000}%/%2.2X\\E\\\\,\n",
    "\tsetab=\\E[%?%p1%{8}%<%t4%p1%d%e%p1%{16}%<%t10%p1%{8}%-%d%e48;5;%p1%d%;m,\n",
    "\tsetaf=\\E[%?%p1%{8}%<%t3%p1%d%e%p1%{16}%<%t9%p1%{8}%-%d%e38;5;%p1%d%;m,\n",
    "\tuse=syncterm,\n",
};

int
st_terminfo_write(FILE *stream)
{
	static const struct {
		unsigned columns;
		unsigned rows;
	} sizes[] = {
	    {80,  25},
	    {80,  28},
	    {80,  30},
	    {80,  43},
	    {80,  50},
	    {80,  60},
	    {132, 25},
	    {132, 28},
	    {132, 30},
	    {132, 34},
	    {132, 37},
	    {132, 43},
	    {132, 50},
	    {132, 52},
	    {132, 60},
	};

	static const char *const suffixes[] = {"", "-bitmap"};

	if (stream == NULL)
		return -1;
	for (size_t i = 0; i < sizeof(parts) / sizeof(parts[0]); ++i) {
		if (fputs(parts[i], stream) == EOF)
			return -1;
	}
	for (size_t i = 0; i < sizeof(suffixes) / sizeof(suffixes[0]); ++i) {
		const char *suffix = suffixes[i];
		if (fprintf(stream, "syncterm-w%s|SyncTERM Wide,\n\tcols#132,use=syncterm%s,\n", suffix, suffix)
		    < 0)
			return -1;
		/* Fixed-size names count usable lines, excluding any status row. */
		for (size_t j = 0; j < sizeof(sizes) / sizeof(sizes[0]); ++j) {
			const char *wide = sizes[j].columns == 132 ? "-w" : "";
			for (unsigned status = 0; status <= 1; ++status) {
				unsigned lines = sizes[j].rows - status;
				if (fprintf(stream,
					"syncterm-%u%s%s|SyncTERM %ux%u %s Status Line,\n"
					"\tcols#%u,lines#%u,use=syncterm%s,\n",
					lines, wide, suffix, sizes[j].columns, sizes[j].rows,
					status ? "With" : "No", sizes[j].columns, lines, suffix)
				    < 0)
					return -1;
			}
		}
	}
	return 0;
}
