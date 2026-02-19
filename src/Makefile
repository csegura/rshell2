# RSHELL2 Makefile for Open Watcom (wmake)
# Works on both DOS (wmake) and Linux (wmake cross-compile)

CC = wcc
AS = wasm
LD = wlink

CFLAGS = -0 -ms -oh -os -s -zp1 -zpw -we
AFLAGS = -ms -0

!ifdef __MSDOS__
OBJDIR = obj
BINDIR = bin
%WATCOM  = C:\DEVEL\WATCOMC
%PATH    = C:\DEVEL\WATCOMC\BINW;$(%PATH)
%INCLUDE = C:\DEVEL\WATCOMC\H
!else
OBJDIR = ../obj
BINDIR = ../bin
!endif

OBJS = $(OBJDIR)/pktcb.obj $(OBJDIR)/pktdrv.obj $(OBJDIR)/miniudp.obj $(OBJDIR)/rshell2.obj

$(BINDIR)/rshell2.exe : $(OBJS)
	@if not exist $(BINDIR) mkdir $(BINDIR)
	%write wl.lnk system dos
	%append wl.lnk option map=$(BINDIR)/rshell2
	%append wl.lnk option eliminate
	%append wl.lnk option stack=4096
	%append wl.lnk name $@
	%append wl.lnk file {$(OBJS)}
	$(LD) @wl.lnk

$(OBJDIR)/pktcb.obj : pktcb.asm
	@if not exist $(OBJDIR) mkdir $(OBJDIR)
	$(AS) $(AFLAGS) -fo=$@ $<

$(OBJDIR)/pktdrv.obj : pktdrv.c pktdrv.h
	@if not exist $(OBJDIR) mkdir $(OBJDIR)
	$(CC) $(CFLAGS) -fo=$@ $[@

$(OBJDIR)/miniudp.obj : miniudp.c miniudp.h
	@if not exist $(OBJDIR) mkdir $(OBJDIR)
	$(CC) $(CFLAGS) -fo=$@ $[@

$(OBJDIR)/rshell2.obj : rshell2.c protocol.h miniudp.h pktdrv.h
	@if not exist $(OBJDIR) mkdir $(OBJDIR)
	$(CC) $(CFLAGS) -fo=$@ $[@

clean : .symbolic
!ifdef __MSDOS__
	-del $(OBJDIR)\*.obj
	-del $(BINDIR)\*.exe
	-del wl.lnk
	-rmdir $(OBJDIR)
	-rmdir $(BINDIR)
!else
	-rm -rf $(OBJDIR) $(BINDIR) wl.lnk
!endif
