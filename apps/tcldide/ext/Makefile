TDOMVERSION=0.9.6
TCLLIBVERSION=1.18
RLJSONVERSION=0.9.7
PATCHDIR=$(CURDIR)/../../../patches

BUILDDIR=../jsbuild
LIBRARYDIR=../library

BCFLAGS?=-Oz -s WASM=1

# Pinned source packages. The public tDOM tree no longer carries 0.8.3, so the
# version is 0.9.6 from the official downloads page. Checksums are verified
# before a cached file is used, so a mirror that changes the archive stops the
# prep instead of producing a tree that differs from the recorded one.
CACHE=$(CURDIR)/../ignored-area/tarballs
TDOM_ARCHIVE=$(CACHE)/tdom-$(TDOMVERSION)-src.tgz
TDOM_URL=https://tdom.org/downloads/tdom-$(TDOMVERSION)-src.tgz
TDOM_SHA256=6d24734aef46d1dc16f3476685414794d6a4e65f48079e1029374477104e8319
RLJSON_ARCHIVE=$(CACHE)/rl_json-$(RLJSONVERSION).zip
RLJSON_URL=https://github.com/RubyLane/rl_json/archive/refs/tags/$(RLJSONVERSION).zip
RLJSON_SHA256=e84ec0ac17abcc2c7e5f032633c0c76ce0217f1142fc2e6ce29295615ab9774f
TCLLIB_ARCHIVE=$(CACHE)/tcllib-$(TCLLIBVERSION).tar.gz
TCLLIB_URL=https://github.com/tcltk/tcllib/archive/refs/tags/tcllib-1-18.tar.gz
TCLLIB_SHA256=139bb81b4b232804e39885839937d6a36c80fb51f48d537309dc3a92ad4f2137

# Use a cached archive when its checksum still matches, otherwise download it
# again. $1 archive path, $2 sha256, $3 url.
define fetch_source
	@if [ -f "$(1)" ] && echo "$(2)  $(1)" | sha256sum -c - >/dev/null 2>&1; then \
		echo "using cached $(1)"; \
	else \
		mkdir -p "$(CACHE)"; \
		echo "fetching $(3)"; \
		curl -fL --retry 3 --retry-delay 2 -o "$(1).part" "$(3)" \
			&& mv "$(1).part" "$(1)"; \
		echo "$(2)  $(1)" | sha256sum -c -; \
	fi
endef

.PHONY: tdom prep sources tcllibprep tdomprep tdomconfig tdom todminstall rljsonprep rljsonconfig rljson rljsoninstall

# One command for a clean checkout. Sources come from the cache when present,
# so this also works offline once the archives are staged. The build steps run
# as separate make invocations instead of prerequisites, because configure has
# to follow the unpack and the module build has to follow configure.
prep: sources
	$(MAKE) tcllibprep
	$(MAKE) tdomprep
	$(MAKE) tdomconfig
	$(MAKE) todminstall
	$(MAKE) rljsonprep
	$(MAKE) rljsonconfig
	$(MAKE) rljsoninstall

sources:
	$(call fetch_source,$(TDOM_ARCHIVE),$(TDOM_SHA256),$(TDOM_URL))
	$(call fetch_source,$(RLJSON_ARCHIVE),$(RLJSON_SHA256),$(RLJSON_URL))
	$(call fetch_source,$(TCLLIB_ARCHIVE),$(TCLLIB_SHA256),$(TCLLIB_URL))

tdom:
	cd tdom && emmake make -j

tdomconfig:
	cd tdom && emconfigure ./configure --host=wasm32-unknown-emscripten --disable-threads --disable-shared --disable-stubs \
		--with-tcl=$(CURDIR)/$(BUILDDIR)/lib/ --prefix=$(CURDIR)/$(BUILDDIR)/lib/
	cd tdom && sed -i 's/-O2/$(BCFLAGS)/g' Makefile

tdomprep: sources
	rm -rf tdom
	mkdir -p tdom
	tar -C tdom --strip-components=1 -xzf $(TDOM_ARCHIVE)

todminstall: tdom
	cd tdom && make install

tdomclean:
	cd tdom && make clean

tdomdistclean:
	if [ -e tdom/Makefile ] ; then cd tdom && make distclean ; fi

tcllib:
	mkdir -p $(LIBRARYDIR)
	for m in json ncgi fileutil cmdline uri html javascript; do cp -rf tcllib-$(TCLLIBVERSION)/modules/$$m $(LIBRARYDIR); done
	find $(LIBRARYDIR) -type f | grep -v '\.tcl$$' | xargs rm -f

tcllibprep: sources
	rm -rf tcllib-$(TCLLIBVERSION)
	mkdir -p tcllib-$(TCLLIBVERSION)
	tar -C tcllib-$(TCLLIBVERSION) --strip-components=1 -xzf $(TCLLIB_ARCHIVE)

rljsoninstall: rljson
	cd rl_json && make install

rljsonclean:
	cd rl_json && make clean

rljsondistclean:
	if [ -e rl_json/Makefile ] ; then cd rl_json && make distclean ; fi

rljson:
	cd rl_json && emmake make -j

rljsonconfig:
	cd rl_json && emconfigure ./configure --host=wasm32-unknown-emscripten --disable-threads --disable-shared \
		--with-tcl=$(CURDIR)/$(BUILDDIR)/lib/ --prefix=$(CURDIR)/$(BUILDDIR)/ \
		--exec-prefix=$(CURDIR)/$(BUILDDIR)/

rljsonprep: sources
	rm -rf rl_json /tmp/rl_json-$(RLJSONVERSION)
	mkdir -p rl_json
	unzip -q -o -d /tmp/ $(RLJSON_ARCHIVE)
	mv /tmp/rl_json-$(RLJSONVERSION)/* rl_json/ && rm -rf /tmp/rl_json-$(RLJSONVERSION)
	cd rl_json && git apply -p1 $(PATCHDIR)/rl_json/0001-build-without-tcl-stubs.patch
	cd rl_json && autoconf

rljsonpatch: sources
	rm -rf /tmp/rl_json-$(RLJSONVERSION)
	unzip -q -o -d /tmp/ $(RLJSON_ARCHIVE)
	if [ -e rl_json/Makefile ] ; then cd rl_json && make distclean ; fi
	rm -rf rl_json/autom4te.cache rl_json/configure /tmp/rl_json-$(RLJSONVERSION)/configure /tmp/rl_json-$(RLJSONVERSION)/.gitignore
	echo `diff -ruN /tmp/rl_json-$(RLJSONVERSION) rl_json > $(PATCHDIR)/rl_json/0001-build-without-tcl-stubs.patch`
	rm -rf /tmp/rl_json-$(RLJSONVERSION)

reset:
	@read -p "This deletes ./rl_jsontcl, ./tdom, tcllib*, are you sure? Type 'YES I am sure' if so: " P && [ "$$P" = "YES I am sure" ]
	rm -rf rl_json tdom tcllib-1.18
