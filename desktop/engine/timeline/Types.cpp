#include "timeline/Types.h"

#include <QUuid>

namespace studioflow::timeline {

EntityId generateId() {
    return QUuid::createUuid().toString(QUuid::WithoutBraces).toStdString();
}

}  // namespace studioflow::timeline
