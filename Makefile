# Makefile for TuxedoJS for PC
# Inspiré de .3-TuxedoSSH-for-PC\Makefile
# Cible : tuxjs.exe avec QuickJS, FLTK, libssh2, OpenSSL
# Plateforme : Windows (MSYS2 UCRT64 ou MinGW-w64)
# Auteur : Adapté de TuxedoSSH for PC

# ----------------------------
# Compilateur et drapeaux
# ----------------------------
CC  := gcc
CXX := g++

# QuickJS est vendorisé dans third_party/quickjs. Le code C++ l'inclut via
# <quickjs/quickjs.h>, donc l'include path doit être "third_party" (et non
# "third_party/quickjs").
QJS_DIR     := third_party/quickjs
QJS_VERSION := $(shell cat $(QJS_DIR)/VERSION)
# gnu11 (et non c11) : quickjs.c utilise l'extension GNU `asm volatile`.
QJS_CFLAGS  := -std=gnu11 -O2 -I $(QJS_DIR) -DCONFIG_VERSION=\"$(QJS_VERSION)\"

#CXXFLAGS := -std=c++17 -Wall -Wextra -Wpedantic -O2 
CXXFLAGS := -std=c++23 -Wall -Wextra -Wpedantic -O2 \
    -I src \
    -isystem third_party \
    -isystem third_party/quickjs \
    $(shell fltk-config --cxxflags) \
    $(shell pkg-config --cflags libssh2)

# ----------------------------
# Liens et bibliothèques
# ----------------------------
LDFLAGS :=
LDLIBS :=

# ----------------------------
# Détection OS
# ----------------------------
ifeq ($(OS),Windows_NT)
  TARGET_EXT := .exe
  WINDOWS_BUILD := 1
  # Pour MSYS2 UCRT64 ou MinGW-w64
  LDFLAGS += -static
  LDLIBS += -lws2_32 \
      -liphlpapi \
      $(shell fltk-config --use-images --ldstaticflags | sed 's/.dll//g') \
      $(shell pkg-config --static --libs libssh2) \
      -lcrypto -lpthread -lm
else
  UNAME_S := $(shell uname -s)
  ifeq ($(UNAME_S),Linux)
    # Linux : FLTK et OpenSSL en dynamique, libssh2 en statique
    LDLIBS += $(shell fltk-config --use-images --ldflags)
    LDLIBS += -Wl,-Bstatic $(shell pkg-config --static --libs libssh2) -lcrypto -Wl,-Bdynamic -lpthread -lm
  endif
endif

# ----------------------------
# Chemins et cibles
# ----------------------------
SRCDIR := src
OBJDIR := build
TARGET := tuxjs$(TARGET_EXT)

# ----------------------------
# Ressources (icône embeddée)
# ----------------------------
# Windows : ressources PE compilées avec windres.
# Le .rc n'est compilé que si l'icône (SmartTuxJS.png) est présente : le dépôt
# ne la fournit pas encore, et windres échouerait sur une ressource absente.
ifeq ($(WINDOWS_BUILD),1)
  WINDRES ?= windres
  RES_SRC := msvc/TuxedoJS.rc
  RES_OBJ := $(OBJDIR)/appicon_res.o
  ifneq ($(wildcard SmartTuxJS.png),)
    CXXFLAGS += -DTUXJS_EMBEDDED_PNG -I.
    RES_OBJS := $(RES_OBJ)
  endif
endif

# ----------------------------
# Sources et objets
# ----------------------------
SOURCES := $(shell find $(SRCDIR) -name '*.cpp' | sort)
OBJECTS := $(patsubst $(SRCDIR)/%.cpp,$(OBJDIR)/%.o,$(SOURCES))

# QuickJS : sources C (et non C++) à compiler séparément.
QJS_SOURCES := $(QJS_DIR)/quickjs.c \
               $(QJS_DIR)/cutils.c \
               $(QJS_DIR)/dtoa.c \
               $(QJS_DIR)/libregexp.c \
               $(QJS_DIR)/libunicode.c
QJS_OBJECTS := $(patsubst $(QJS_DIR)/%.c,$(OBJDIR)/quickjs/%.o,$(QJS_SOURCES))

DEPS := $(OBJECTS:.o=.d) $(QJS_OBJECTS:.o=.d)

.PHONY: all clean run

all: SmartTuxJS.png $(TARGET)

$(TARGET): $(OBJECTS) $(QJS_OBJECTS) $(RES_OBJS)
	$(LINK.cc) $(OBJECTS) $(QJS_OBJECTS) $(RES_OBJS) $(LOADLIBES) $(LDLIBS) -o $@
	@echo $(RES_OBJS)

SmartTuxJS.png : SmartTuxJS.svg
	rsvg-convert -w 512 -h 512 SmartTuxJS.svg -o SmartTuxJS.png
	magick SmartTuxJS.png -background transparent -define icon:auto-resize=256,128,64,48,32,16 msvc/appicon.ico

# Règle pour la ressource Windows (uniquement si l'icône est disponible)
ifneq ($(RES_OBJS),)
$(RES_OBJ): $(RES_SRC) SmartTuxJS.png
	@mkdir -p $(dir $@)
	$(WINDRES) -O coff -I. -i $< -o $@
endif

# Règle de compilation .cpp → .o
$(OBJDIR)/%.o: $(SRCDIR)/%.cpp
	@mkdir -p $(dir $@)
	$(CXX) $(CXXFLAGS) -MMD -MP -c $< -o $@

# Règle de compilation QuickJS .c → .o
$(OBJDIR)/quickjs/%.o: $(QJS_DIR)/%.c
	@mkdir -p $(dir $@)
	$(CC) $(QJS_CFLAGS) -MMD -MP -c $< -o $@

# Cibles de nettoyage et d'exécution
run: $(TARGET)
	@./$(TARGET)

clean:
	rm -rf $(OBJDIR) $(TARGET)

-include $(DEPS)
