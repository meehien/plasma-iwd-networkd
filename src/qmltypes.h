// QML registrations for the backend; the classes live in iwdnetworkdcore.
#pragma once
#include <QtQml/qqmlregistration.h>
#include "iwdmanager.h"
#include "linkmodel.h"
#include "networkdmanager.h"
#include "networkmodel.h"

struct IwdManagerForeign {
    Q_GADGET
    QML_FOREIGN(IwdManager)
    QML_NAMED_ELEMENT(IwdManager)
};
struct NetworkdManagerForeign {
    Q_GADGET
    QML_FOREIGN(NetworkdManager)
    QML_NAMED_ELEMENT(NetworkdManager)
};
struct NetworkModelForeign {
    Q_GADGET
    QML_FOREIGN(NetworkModel)
    QML_NAMED_ELEMENT(NetworkModel)
    QML_UNCREATABLE("Owned by IwdManager")
};
struct LinkModelForeign {
    Q_GADGET
    QML_FOREIGN(LinkModel)
    QML_NAMED_ELEMENT(LinkModel)
    QML_UNCREATABLE("Owned by NetworkdManager")
};
