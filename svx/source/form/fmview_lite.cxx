/* -*- Mode: C++; tab-width: 4; indent-tabs-mode: nil; c-basic-offset: 4 -*- */
/*
 * This file is part of the LibreOffice project.
 *
 * This Source Code Form is subject to the terms of the Mozilla Public
 * License, v. 2.0. If a copy of the MPL was not distributed with this
 * file, You can obtain one at http://mozilla.org/MPL/2.0/.
 */

#include <svx/fmview.hxx>

#include <fmvwimp.hxx>
#include <fmobj.hxx>
#include <svx/dataaccessdescriptor.hxx>
#include <svx/fmmodel.hxx>
#include <svx/fmpage.hxx>
#include <svx/svdpagv.hxx>

using namespace ::com::sun::star;

FmFormView::FmFormView(SdrModel& rSdrModel, OutputDevice* pOut)
    : E3dView(rSdrModel, pOut)
{
    Init();
}

void FmFormView::Init()
{
    m_pFormShell = nullptr;
    m_pImpl = nullptr;

    if (auto pFormModel = dynamic_cast<FmFormModel*>(&GetModel()))
        SetDesignMode(pFormModel->GetOpenInDesignMode());
}

FmFormView::~FmFormView() = default;

rtl::Reference<SdrObject> FmFormView::CreateFieldControl(std::u16string_view) const
{
    return nullptr;
}

rtl::Reference<SdrObject> FmFormView::CreateFieldControl(const svx::ODataAccessDescriptor&)
{
    return nullptr;
}

rtl::Reference<SdrObject> FmFormView::CreateXFormsControl(const svx::OXFormsDescriptor&)
{
    return nullptr;
}

void FmFormView::MarkListHasChanged()
{
    E3dView::MarkListHasChanged();
}

void FmFormView::AddDeviceToPaintView(OutputDevice& rNewDev)
{
    E3dView::AddDeviceToPaintView(rNewDev);
}

void FmFormView::DeleteDeviceFromPaintView(OutputDevice& rOldDev)
{
    E3dView::DeleteDeviceFromPaintView(rOldDev);
}

void FmFormView::createControlLabelPair(OutputDevice const*, sal_Int32, sal_Int32,
                                        const uno::Reference<beans::XPropertySet>&,
                                        const uno::Reference<util::XNumberFormats>&, SdrObjKind,
                                        SdrInventor, SdrObjKind, SdrModel&,
                                        rtl::Reference<SdrUnoObj>& rpLabel,
                                        rtl::Reference<SdrUnoObj>& rpControl)
{
    rpLabel.clear();
    rpControl.clear();
}

SdrPageView* FmFormView::ShowSdrPage(SdrPage* pPage)
{
    return E3dView::ShowSdrPage(pPage);
}

void FmFormView::HideSdrPage()
{
    E3dView::HideSdrPage();
}

bool FmFormView::MouseButtonDown(const MouseEvent& rMEvt, OutputDevice* pWin)
{
    return E3dView::MouseButtonDown(rMEvt, pWin);
}

void FmFormView::GrabFirstControlFocus()
{
}

uno::Reference<form::runtime::XFormController>
FmFormView::GetFormController(const uno::Reference<form::XForm>&, const OutputDevice&) const
{
    return nullptr;
}

bool FmFormView::KeyInput(const KeyEvent& rKEvt, vcl::Window* pWin)
{
    return E3dView::KeyInput(rKEvt, pWin);
}

FmFormPage* FmFormView::GetCurPage()
{
    SdrPageView* pPageView = GetSdrPageView();
    return pPageView ? dynamic_cast<FmFormPage*>(pPageView->GetPage()) : nullptr;
}

void FmFormView::ActivateControls(SdrPageView const*)
{
}

void FmFormView::DeactivateControls(SdrPageView const*)
{
}

void FmFormView::ChangeDesignMode(bool bDesign)
{
    SetDesignMode(bDesign);
}

void FmFormView::InsertControlContainer(const uno::Reference<awt::XControlContainer>&)
{
}

void FmFormView::RemoveControlContainer(const uno::Reference<awt::XControlContainer>&)
{
}

SdrPaintWindow* FmFormView::BeginCompleteRedraw(OutputDevice* pOut)
{
    return E3dView::BeginCompleteRedraw(pOut);
}

void FmFormView::EndCompleteRedraw(SdrPaintWindow& rPaintWindow, bool bPaintFormLayer,
                                   sdr::contact::ViewObjectContactRedirector* pRedirector)
{
    E3dView::EndCompleteRedraw(rPaintWindow, bPaintFormLayer, pRedirector);
}

bool FmFormView::checkUnMarkAll(const uno::Reference<uno::XInterface>&)
{
    UnmarkAll();
    return true;
}

FmFormObj* FmFormView::getMarkedGrid() const
{
    return nullptr;
}

/* vim:set shiftwidth=4 softtabstop=4 expandtab: */
