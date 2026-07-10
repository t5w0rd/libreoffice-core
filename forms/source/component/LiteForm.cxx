/* -*- Mode: C++; tab-width: 4; indent-tabs-mode: nil; c-basic-offset: 4 -*- */
/*
 * This file is part of the LibreOffice project.
 *
 * This Source Code Form is subject to the terms of the Mozilla Public
 * License, v. 2.0. If a copy of the MPL was not distributed with this
 * file, You can obtain one at http://mozilla.org/MPL/2.0/.
 */

#include <InterfaceContainer.hxx>
#include <services.hxx>

#include <com/sun/star/container/XNamed.hpp>
#include <com/sun/star/form/XForm.hpp>
#include <com/sun/star/form/XLoadable.hpp>
#include <com/sun/star/form/XReset.hpp>
#include <com/sun/star/form/XResetListener.hpp>
#include <com/sun/star/io/XObjectInputStream.hpp>
#include <com/sun/star/io/XObjectOutputStream.hpp>
#include <com/sun/star/lang/XServiceInfo.hpp>
#include <com/sun/star/util/XCloneable.hpp>

#include <comphelper/basicio.hxx>
#include <comphelper/interfacecontainer3.hxx>
#include <comphelper/sequence.hxx>
#include <comphelper/uno3.hxx>
#include <cppuhelper/implbase5.hxx>
#include <cppuhelper/supportsservice.hxx>
#include <rtl/ref.hxx>

namespace frm
{
namespace
{
typedef cppu::ImplHelper5<css::form::XForm, css::form::XLoadable, css::form::XReset,
                          css::container::XNamed, css::lang::XServiceInfo>
    LiteForm_BASE;

class LiteForm final : public OFormComponents, public LiteForm_BASE
{
    OUString m_sName;
    bool m_bLoaded = false;
    comphelper::OInterfaceContainerHelper3<css::form::XLoadListener> m_aLoadListeners;
    comphelper::OInterfaceContainerHelper3<css::form::XResetListener> m_aResetListeners;

public:
    explicit LiteForm(const css::uno::Reference<css::uno::XComponentContext>& rxContext)
        : OFormComponents(rxContext)
        , m_sName(u"Standard"_ustr)
        , m_aLoadListeners(m_aMutex)
        , m_aResetListeners(m_aMutex)
    {
    }

    LiteForm(const LiteForm& rSource)
        : OFormComponents(static_cast<const OFormComponents&>(rSource))
        , m_sName(rSource.m_sName)
        , m_bLoaded(rSource.m_bLoaded)
        , m_aLoadListeners(m_aMutex)
        , m_aResetListeners(m_aMutex)
    {
    }

    DECLARE_UNO3_AGG_DEFAULTS(LiteForm, OFormComponents)

    css::uno::Any SAL_CALL queryAggregation(const css::uno::Type& rType) override
    {
        css::uno::Any aReturn = LiteForm_BASE::queryInterface(rType);
        if (!aReturn.hasValue())
            aReturn = OFormComponents::queryAggregation(rType);
        return aReturn;
    }

    css::uno::Sequence<css::uno::Type> SAL_CALL getTypes() override
    {
        return comphelper::concatSequences(LiteForm_BASE::getTypes(), OFormComponents::getTypes());
    }

    css::uno::Sequence<sal_Int8> SAL_CALL getImplementationId() override
    {
        return css::uno::Sequence<sal_Int8>();
    }

    css::uno::Reference<css::util::XCloneable> SAL_CALL createClone() override
    {
        rtl::Reference<LiteForm> pClone = new LiteForm(*this);
        pClone->clonedFrom(*this);
        return static_cast<OFormComponents*>(pClone.get());
    }

    OUString SAL_CALL getServiceName() override { return FRM_COMPONENT_FORM; }

    void SAL_CALL write(const css::uno::Reference<css::io::XObjectOutputStream>& rxOutStream) override
    {
        OFormComponents::write(rxOutStream);
        rxOutStream->writeShort(0x0001);
        rxOutStream << m_sName;
    }

    void SAL_CALL read(const css::uno::Reference<css::io::XObjectInputStream>& rxInStream) override
    {
        OFormComponents::read(rxInStream);
        const sal_Int16 nVersion = rxInStream->readShort();
        if (nVersion >= 0x0001)
            rxInStream >> m_sName;
    }

    OUString SAL_CALL getImplementationName() override
    {
        return u"com.sun.star.comp.forms.LiteForm"_ustr;
    }

    sal_Bool SAL_CALL supportsService(const OUString& rServiceName) override
    {
        return cppu::supportsService(this, rServiceName);
    }

    css::uno::Sequence<OUString> SAL_CALL getSupportedServiceNames() override
    {
        return { FRM_SUN_FORMCOMPONENT, u"com.sun.star.form.FormComponents"_ustr,
                 FRM_SUN_COMPONENT_FORM, FRM_SUN_COMPONENT_HTMLFORM,
                 FRM_SUN_COMPONENT_DATAFORM, FRM_COMPONENT_FORM };
    }

    OUString SAL_CALL getName() override { return m_sName; }

    void SAL_CALL setName(const OUString& rName) override { m_sName = rName; }

    css::uno::Reference<css::uno::XInterface> SAL_CALL getParent() override
    {
        return OFormComponents::getParent();
    }

    void SAL_CALL setParent(const css::uno::Reference<css::uno::XInterface>& rxParent) override
    {
        OFormComponents::setParent(rxParent);
    }

    void SAL_CALL load() override
    {
        if (m_bLoaded)
            return;
        m_bLoaded = true;
        css::lang::EventObject aEvent(static_cast<css::uno::XWeak*>(this));
        m_aLoadListeners.notifyEach(&css::form::XLoadListener::loaded, aEvent);
    }

    void SAL_CALL unload() override
    {
        if (!m_bLoaded)
            return;
        css::lang::EventObject aEvent(static_cast<css::uno::XWeak*>(this));
        m_aLoadListeners.notifyEach(&css::form::XLoadListener::unloading, aEvent);
        m_bLoaded = false;
        m_aLoadListeners.notifyEach(&css::form::XLoadListener::unloaded, aEvent);
    }

    void SAL_CALL reload() override
    {
        css::lang::EventObject aEvent(static_cast<css::uno::XWeak*>(this));
        m_aLoadListeners.notifyEach(&css::form::XLoadListener::reloading, aEvent);
        m_bLoaded = true;
        m_aLoadListeners.notifyEach(&css::form::XLoadListener::reloaded, aEvent);
    }

    sal_Bool SAL_CALL isLoaded() override { return m_bLoaded; }

    void SAL_CALL addLoadListener(const css::uno::Reference<css::form::XLoadListener>& rxListener) override
    {
        m_aLoadListeners.addInterface(rxListener);
    }

    void SAL_CALL removeLoadListener(
        const css::uno::Reference<css::form::XLoadListener>& rxListener) override
    {
        m_aLoadListeners.removeInterface(rxListener);
    }

    void SAL_CALL reset() override
    {
        css::lang::EventObject aEvent(static_cast<css::uno::XWeak*>(this));
        m_aResetListeners.notifyEach(&css::form::XResetListener::resetted, aEvent);
    }

    void SAL_CALL addResetListener(const css::uno::Reference<css::form::XResetListener>& rxListener) override
    {
        m_aResetListeners.addInterface(rxListener);
    }

    void SAL_CALL removeResetListener(
        const css::uno::Reference<css::form::XResetListener>& rxListener) override
    {
        m_aResetListeners.removeInterface(rxListener);
    }

    void SAL_CALL disposing() override
    {
        css::lang::EventObject aEvent(static_cast<css::uno::XWeak*>(this));
        m_aLoadListeners.disposeAndClear(aEvent);
        m_aResetListeners.disposeAndClear(aEvent);
        OFormComponents::disposing();
    }
};
}
}

extern "C" SAL_DLLPUBLIC_EXPORT css::uno::XInterface*
com_sun_star_comp_forms_LiteForm_get_implementation(css::uno::XComponentContext* context,
                                                    css::uno::Sequence<css::uno::Any> const&)
{
    return cppu::acquire(new frm::LiteForm(context));
}

/* vim:set shiftwidth=4 softtabstop=4 expandtab: */
