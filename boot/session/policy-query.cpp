// SPDX-License-Identifier: MIT
#include "policy-query.hpp"

int main(int argc, char** argv) {
    if (argc == 2 && !strcmp(argv[1], "--bootstrap"))
        return uke::session::hosted::PolicyQuery::serve() ? 0 : 125;
    return argc == 1 && uke::session::hosted::PolicyQuery::ready() ? 0 : 125;
}
