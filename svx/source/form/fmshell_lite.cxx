/* -*- Mode: C++; tab-width: 4; indent-tabs-mode: nil; c-basic-offset: 4 -*- */
/*
 * This file is part of the LibreOffice project.
 *
 * This Source Code Form is subject to the terms of the Mozilla Public
 * License, v. 2.0. If a copy of the MPL was not distributed with this
 * file, You can obtain one at http://mozilla.org/MPL/2.0/.
 */

#include <svx/fmshell.hxx>

#include <fmshimp.hxx>
#include <sfx2/app.hxx>
#include <sfx2/objface.hxx>
#include <sfx2/request.hxx>
#include <sfx2/viewsh.hxx>
#include <svl/itemset.hxx>
#include <svx/fmmodel.hxx>
#include <svx/fmpage.hxx>
#include <svx/fmview.hxx>
#include <svx/svxids.hrc>
#include <svx/svdpagv.hxx>

#define ShellClass_FmFormShell
#include <svxslots.hxx>

using namespace ::com::sun::star;

FmDesignModeChangedHint::FmDesignModeChangedHint(bool bDesMode)
    : SfxHint(SfxHintId::FmDesignModeChanged)
    , m_bDesignMode(bDesMode)
{
}

FmDesignModeChangedHint::~FmDesignModeChangedHint() = default;

SFX_IMPL_INTERFACE(FmFormShell, SfxShell)

void FmFormShell::InitInterface_Impl()
{
}

FmFormShell::FmFormShell(SfxViewShell* pParent, FmFormView* pView)
    : SfxShell(pParent)
    , m_pFormView(pView)
    , m_pFormModel(nullptr)
    , m_nLastSlot(0)
    , m_bDesignMode(true)
    , m_bHasForms(false)
{
    if (SfxGetpApp())
        SetPool(&SfxGetpApp()->GetPool());
    SetName(u"Form"_ustr);

    FmFormView* pInitialView = m_pFormView;
    m_pFormView = nullptr;
    SetView(pInitialView);
}

FmFormShell::~FmFormShell()
{
    SetView(nullptr);
}

void FmFormShell::NotifyMarkListChanged(FmFormView*)
{
}

bool FmFormShell::PrepareClose(bool)
{
    return true;
}

void FmFormShell::impl_setDesignMode(bool bDesign)
{
    m_bDesignMode = bDesign;
    if (m_pFormView)
        m_pFormView->ChangeDesignMode(bDesign);
    UIFeatureChanged();
}

bool FmFormShell::HasUIFeature(SfxShellFeature) const
{
    return false;
}

void FmFormShell::Execute(SfxRequest&)
{
}

void FmFormShell::GetState(SfxItemSet&)
{
}

void FmFormShell::ExecuteTextAttribute(SfxRequest&)
{
}

void FmFormShell::GetTextAttributeState(SfxItemSet&)
{
}

void FmFormShell::GetFormState(SfxItemSet&, sal_uInt16)
{
}

FmFormPage* FmFormShell::GetCurPage() const
{
    return m_pFormView ? m_pFormView->GetCurPage() : nullptr;
}

void FmFormShell::SetView(FmFormView* pView)
{
    if (m_pFormView)
    {
        m_pFormView->SetFormShell(nullptr, FmFormView::FormShellAccess());
        m_pFormView = nullptr;
        m_pFormModel = nullptr;
    }

    if (!pView)
        return;

    m_pFormView = pView;
    m_pFormView->SetFormShell(this, FmFormView::FormShellAccess());
    m_pFormModel = dynamic_cast<FmFormModel*>(&m_pFormView->GetModel());
    m_bDesignMode = m_pFormView->IsDesignMode();
}

void FmFormShell::DetermineForms(bool)
{
    m_bHasForms = false;
}

bool FmFormShell::GetY2KState(sal_uInt16&)
{
    return false;
}

void FmFormShell::SetY2KState(sal_uInt16)
{
}

void FmFormShell::Activate(bool bMDI)
{
    SfxShell::Activate(bMDI);
}

void FmFormShell::Deactivate(bool bMDI)
{
    SfxShell::Deactivate(bMDI);
}

bool FmFormShell::IsActiveControl() const
{
    return false;
}

void FmFormShell::ForgetActiveControl()
{
}

void FmFormShell::SetControlActivationHandler(const Link<LinkParamNone*, void>&)
{
}

SdrUnoObj* FmFormShell::GetFormControl(const uno::Reference<awt::XControlModel>&,
                                       const SdrView&, const OutputDevice&,
                                       uno::Reference<awt::XControl>& out_rxControl) const
{
    out_rxControl.clear();
    return nullptr;
}

uno::Reference<form::runtime::XFormController>
FmFormShell::GetFormController(const uno::Reference<form::XForm>&, const SdrView&,
                               const OutputDevice&)
{
    return nullptr;
}

void FmFormShell::ToggleControlFocus(const SdrUnoObj&, const SdrView&, const OutputDevice&) const
{
}

std::unique_ptr<svx::ISdrObjectFilter>
FmFormShell::CreateFocusableControlFilter(const SdrView&, const OutputDevice&)
{
    return nullptr;
}

void FmFormShell::SetDesignMode(bool bDesignMode)
{
    if (bDesignMode == m_bDesignMode)
        return;
    impl_setDesignMode(bDesignMode);
}

/* vim:set shiftwidth=4 softtabstop=4 expandtab: */
