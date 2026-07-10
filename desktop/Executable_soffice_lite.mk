# -*- Mode: makefile-gmake; tab-width: 4; indent-tabs-mode: t -*-
#
# This file is part of the LibreOffice project.
#
# This Source Code Form is subject to the terms of the Mozilla Public
# License, v. 2.0. If a copy of the MPL was not distributed with this
# file, You can obtain one at http://mozilla.org/MPL/2.0/.
#

$(eval $(call gb_Executable_Executable,soffice_lite))

$(eval $(call gb_Executable_set_include,soffice_lite,\
    $$(INCLUDE) \
    -I$(SRCDIR)/desktop/source/inc \
    -I$(SRCDIR)/sc/inc \
    -I$(SRCDIR)/sd/inc \
    -I$(SRCDIR)/sw/inc \
))

$(eval $(call gb_Executable_add_defs,soffice_lite,\
    $(if $(DISABLE_DYNLOADING),$(if $(SYSTEM_LIBXML),,-DNOTEST_xmlCleanupParser)) \
))

$(eval $(call gb_Executable_use_externals,soffice_lite,\
    boost_headers \
))

$(eval $(call gb_Executable_use_api,soffice_lite,\
    offapi \
    udkapi \
))

$(eval $(call gb_Executable_use_libraries,soffice_lite,\
    comphelper \
    cppu \
    cppuhelper \
    $(if $(ENABLE_RUST_UNO),rust_uno-cpp) \
    sal \
    sc \
    sd \
    sfx \
    sw \
    tl \
    ucbhelper \
    utl \
    vcl \
))

$(eval $(call gb_Executable_add_runtime_dependencies,soffice_lite,\
    $(call gb_Library_get_target,$(CPPU_ENV)_uno) \
    $(call gb_Library_get_target,localedata_en) \
    $(call gb_AllLangMoTarget_get_target,fwk) \
    $(call gb_UIConfig_get_target,svt) \
    $(call gb_UnoApi_get_target,udkapi) \
    $(call gb_UnoApi_get_target,offapi) \
    $(call gb_UnoApi_get_target,oovbaapi) \
    $(call gb_InternalUnoApi_get_target,scaddins) \
    $(call gb_ExternalPackage_get_target,liblangtag_data) \
))

$(eval $(call gb_Executable_add_exception_objects,soffice_lite,\
    desktop/source/app/litemain \
))

ifeq ($(OS),WNT)

$(eval $(call gb_Executable_set_targettype_gui,soffice_lite,NO))

$(eval $(call gb_Executable_add_default_nativeres,soffice_lite,$(PRODUCTNAME)))

ifeq ($(COM),MSC)

$(eval $(call gb_Executable_add_ldflags,soffice_lite,\
    /STACK:10000000 \
))

endif

endif

# vim: set ts=4 sw=4 et:
