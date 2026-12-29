#include "common/CommonTypes.h"

#include <QUuid>

namespace studioflow::common {

EntityId generateId() {
    return QUuid::createUuid().toString(QUuid::WithoutBraces).toStdString();
}

}  // namespace studioflow::common
