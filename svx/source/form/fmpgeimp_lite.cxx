/* -*- Mode: C++; tab-width: 4; indent-tabs-mode: nil; c-basic-offset: 4 -*- */
/*
 * This file is part of the LibreOffice project.
 *
 * This Source Code Form is subject to the terms of the Mozilla Public
 * License, v. 2.0. If a copy of the MPL was not distributed with this
 * file, You can obtain one at http://mozilla.org/MPL/2.0/.
 */

#include <fmpgeimp.hxx>

#include <com/sun/star/container/EnumerableMap.hpp>
#include <com/sun/star/container/XNameAccess.hpp>
#include <com/sun/star/beans/XPropertySet.hpp>
#include <com/sun/star/drawing/XControlShape.hpp>
#include <com/sun/star/form/FormComponentType.hpp>
#include <com/sun/star/form/Forms.hpp>

#include <comphelper/processfactory.hxx>
#include <comphelper/types.hxx>
#include <fmobj.hxx>
#include <fmprop.hxx>
#include <fmundo.hxx>
#include <svx/fmmodel.hxx>
#include <svx/fmpage.hxx>
#include <svx/svditer.hxx>

using namespace ::com::sun::star;

FmFormPageImpl::FmFormPageImpl(FmFormPage& rPage)
    : m_rPage(rPage)
    , m_bFirstActivation(true)
    , m_bAttemptedFormCreation(false)
{
}

FmFormPageImpl::~FmFormPageImpl()
{
    xCurrentForm.clear();
    ::comphelper::disposeComponent(m_xForms);
}

void FmFormPageImpl::initFrom(FmFormPageImpl& rForeignImpl)
{
    const uno::Reference<form::XForms> xForeignForms(rForeignImpl.getForms(false));
    if (!xForeignForms.is())
        return;

    try
    {
        m_xForms.set(xForeignForms->createClone(), uno::UNO_QUERY);
    }
    catch (const uno::Exception&)
    {
    }
}

void FmFormPageImpl::setCurForm(const uno::Reference<form::XForm>& xForm)
{
    xCurrentForm = xForm;
}

uno::Reference<form::XForm> FmFormPageImpl::getDefaultForm()
{
    uno::Reference<form::XForms> xForms(getForms());
    if (!xForms.is())
        return nullptr;

    if (xCurrentForm.is() && xCurrentForm->getParent().is())
        return xCurrentForm;

    try
    {
        uno::Reference<container::XIndexAccess> xIndex(xForms, uno::UNO_QUERY_THROW);
        if (xIndex->getCount())
        {
            xCurrentForm.set(xIndex->getByIndex(0), uno::UNO_QUERY);
            return xCurrentForm;
        }

        xCurrentForm.set(form::Forms::create(comphelper::getProcessComponentContext()),
                         uno::UNO_QUERY);
        if (xCurrentForm.is())
            xForms->insertByName(u"Standard"_ustr, uno::Any(xCurrentForm));
    }
    catch (const uno::Exception&)
    {
        xCurrentForm.clear();
    }

    return xCurrentForm;
}

const uno::Reference<form::XForms>& FmFormPageImpl::getForms(bool bForceCreate)
{
    if (m_xForms.is() || !bForceCreate)
        return m_xForms;

    if (!m_bAttemptedFormCreation)
    {
        m_bAttemptedFormCreation = true;
        m_xForms = form::Forms::create(comphelper::getProcessComponentContext());
        if (m_aFormsCreationHdl.IsSet())
            m_aFormsCreationHdl.Call(*this);

        FmFormModel& rFmFormModel(dynamic_cast<FmFormModel&>(m_rPage.getSdrModelFromSdrPage()));
        rFmFormModel.GetUndoEnv().AddForms(uno::Reference<container::XNameContainer>(
            m_xForms, uno::UNO_QUERY));
    }

    return m_xForms;
}

uno::Reference<form::XForm> FmFormPageImpl::findPlaceInFormComponentHierarchy(
    const uno::Reference<form::XFormComponent>& rContent,
    const uno::Reference<sdbc::XDataSource>&, const OUString&, const OUString&, sal_Int32)
{
    if (!rContent.is() || rContent->getParent().is())
        return nullptr;

    return getDefaultForm();
}

uno::Reference<form::XForm> FmFormPageImpl::findFormForDataSource(
    const uno::Reference<form::XForm>&, const uno::Reference<sdbc::XDataSource>&,
    const OUString&, sal_Int32)
{
    return nullptr;
}

OUString FmFormPageImpl::setUniqueName(const uno::Reference<form::XFormComponent>& xFormComponent,
                                       const uno::Reference<form::XForm>& xControls)
{
    OUString sName;
    uno::Reference<beans::XPropertySet> xSet(xFormComponent, uno::UNO_QUERY);
    if (!xSet.is())
        return sName;

    sName = comphelper::getString(xSet->getPropertyValue(FM_PROP_NAME));
    uno::Reference<container::XNameAccess> xNameAccess(xControls, uno::UNO_QUERY);
    if (!sName.isEmpty() && (!xNameAccess.is() || !xNameAccess->hasByName(sName)))
        return sName;

    sal_Int16 nClassId = form::FormComponentType::CONTROL;
    xSet->getPropertyValue(FM_PROP_CLASSID) >>= nClassId;

    OUString sPrefix = u"Control"_ustr;
    if (nClassId == form::FormComponentType::COMMANDBUTTON)
        sPrefix = u"Button"_ustr;
    else if (nClassId == form::FormComponentType::CHECKBOX)
        sPrefix = u"CheckBox"_ustr;
    else if (nClassId == form::FormComponentType::RADIOBUTTON)
        sPrefix = u"RadioButton"_ustr;
    else if (nClassId == form::FormComponentType::FIXEDTEXT)
        sPrefix = u"Label"_ustr;
    else if (nClassId == form::FormComponentType::TEXTFIELD)
        sPrefix = u"TextField"_ustr;

    sal_Int32 nIndex = 1;
    do
    {
        sName = sPrefix + OUString::number(nIndex++);
    }
    while (xNameAccess.is() && xNameAccess->hasByName(sName));

    xSet->setPropertyValue(FM_PROP_NAME, uno::Any(sName));
    return sName;
}

namespace
{
void lcl_insertFormObject(const FmFormObj& rObject, const uno::Reference<container::XMap>& xMap)
{
    const uno::Reference<awt::XControlModel>& xControlModel = rObject.GetUnoControlModel();
    if (!xControlModel.is())
        return;

    uno::Reference<drawing::XControlShape> xControlShape(
        const_cast<FmFormObj&>(rObject).getUnoShape(), uno::UNO_QUERY);
    if (xControlShape.is())
        xMap->put(uno::Any(xControlModel), uno::Any(xControlShape));
}
}

uno::Reference<container::XMap> FmFormPageImpl::impl_createControlShapeMap_nothrow()
{
    uno::Reference<container::XMap> xMap;
    try
    {
        xMap = container::EnumerableMap::create(comphelper::getProcessComponentContext(),
                                                cppu::UnoType<awt::XControlModel>::get(),
                                                cppu::UnoType<drawing::XControlShape>::get());

        SdrObjListIter aPageIter(&m_rPage);
        while (aPageIter.IsMore())
        {
            FmFormObj* pCurrent = FmFormObj::GetFormObject(aPageIter.Next());
            if (pCurrent)
                lcl_insertFormObject(*pCurrent, xMap);
        }
    }
    catch (const uno::Exception&)
    {
        xMap.clear();
    }
    return xMap;
}

uno::Reference<container::XMap> FmFormPageImpl::getControlToShapeMap()
{
    uno::Reference<container::XMap> xControlShapeMap(m_aControlShapeMap.get(), uno::UNO_QUERY);
    if (!xControlShapeMap.is())
    {
        xControlShapeMap = impl_createControlShapeMap_nothrow();
        m_aControlShapeMap = xControlShapeMap;
    }
    return xControlShapeMap;
}

void FmFormPageImpl::formModelAssigned(const FmFormObj&)
{
    m_aControlShapeMap.clear();
}

void FmFormPageImpl::formObjectInserted(const FmFormObj&)
{
    m_aControlShapeMap.clear();
}

void FmFormPageImpl::formObjectRemoved(const FmFormObj&)
{
    m_aControlShapeMap.clear();
}

bool FmFormPageImpl::validateCurForm()
{
    if (xCurrentForm.is() && !xCurrentForm->getParent().is())
        xCurrentForm.clear();
    return xCurrentForm.is();
}

/* vim:set shiftwidth=4 softtabstop=4 expandtab: */
