#include "ResolvedResource.hpp"

namespace httpsserver {

ResolvedResource::ResolvedResource() {
  _matchingNode = NULL;
  _params = NULL;
}

ResolvedResource::~ResolvedResource() {
  // Nodes are server-internal, the parameters belong to the connection
}

bool ResolvedResource::didMatch() {
  return _matchingNode != NULL;
}

HTTPNode * ResolvedResource::getMatchingNode() {
  return _matchingNode;
}

void ResolvedResource::setMatchingNode(HTTPNode * node) {
  _matchingNode = node;
}

ResourceParameters * ResolvedResource::getParams() {
  return _params;
}

void ResolvedResource::setParams(ResourceParameters * params) {
  _params = params;
}

} /* namespace httpsserver */
