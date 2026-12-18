// SPDX-License-Identifier: MIT
#include "policy-query.hpp"

int main(int argc, char**) {
    return argc == 1 && uke::session::hosted::PolicyQuery::ready() ? 0 : 125;
}
