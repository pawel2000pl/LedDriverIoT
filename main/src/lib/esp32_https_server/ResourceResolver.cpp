#include "ResourceResolver.hpp"

namespace httpsserver {

ResourceResolver::ResourceResolver() {
  _defaultNode = NULL;
}

ResourceResolver::~ResourceResolver() {
}

void ResourceResolver::reserveNodes(size_t count) {
  _nodes.reserve(count);
}

/**
 * This method will register the HTTPSNode so it is reachable and its callback gets called for a request
 */
void ResourceResolver::registerNode(HTTPNode *node) {
  _nodes.push_back(node);
}

/**
 * This method can be used to deactivate a HTTPSNode that has been registered previously
 */
void ResourceResolver::unregisterNode(HTTPNode *node) {
  _nodes.erase(std::remove(_nodes.begin(), _nodes.end(), node), _nodes.end());
  if (_defaultNode == node) {
    _defaultNode = NULL;
  }
}

void ResourceResolver::resolveNode(const std::string &method, const std::string &url, ResolvedResource &resolvedResource, HTTPNodeType nodeType, ResourceParameters * params) {
  // Reset the resource
  resolvedResource.setMatchingNode(NULL);
  resolvedResource.setParams(NULL);

  // Split URL in resource name and request params. Request params start after an optional '?'
  size_t reqparamIdx = url.find('?');
  // Store this index to stop path parsing there
  size_t pathEnd = reqparamIdx != std::string::npos ? reqparamIdx : url.size();

  // Set request params in params object if a '?' exists
  size_t queryParamCount = 0;
  if (reqparamIdx != std::string::npos) {
    queryParamCount = 1 + std::count(url.begin() + reqparamIdx, url.end(), '&');
  }
  params->reset(queryParamCount);
  if (reqparamIdx != std::string::npos) {
    do {
      // Drop the '?' or '&'
      reqparamIdx += 1;

      // Parameters are separated by '&'
      size_t nextparamIdx = url.find('&', reqparamIdx);
      size_t paramEnd = nextparamIdx == std::string::npos ? url.size() : nextparamIdx;

      if (paramEnd > reqparamIdx) {
        // Find the position where the string has to be split ("name=value")
        size_t nvSplitIdx = url.find('=', reqparamIdx);
        if (nvSplitIdx > paramEnd) {
          nvSplitIdx = std::string::npos;
        }

        // Use empty string if only name is set. /foo?bar&baz=1 will return "" for bar
        size_t nameEnd = nvSplitIdx != std::string::npos ? nvSplitIdx : paramEnd;
        std::string name  = urlDecode(url.substr(reqparamIdx, nameEnd - reqparamIdx));
        std::string value;
        if (nvSplitIdx != std::string::npos) {
          value = urlDecode(url.substr(nvSplitIdx + 1, paramEnd - nvSplitIdx - 1));
        }

        // Now we finally have name and value.
        params->setQueryParameter(name, value);
      }

      // Update reqparamIdx
      reqparamIdx = nextparamIdx;

    } while(reqparamIdx != std::string::npos);
  }


  // Check whether a resource matches

  for(HTTPNode *node : _nodes) {
    if (node->_nodeType != nodeType) {
      continue;
    }
    if (!(
      // For handler functions, check the method declared with the node
      (node->_nodeType==HANDLER_CALLBACK && ((ResourceNode*)node)->_method == method) ||
      // For websockets, the specification says that GET is the only choice
      (node->_nodeType==WEBSOCKET && method=="GET")
    )) {
      continue;
    }
    HTTPS_LOGD("Testing route %s", node->_path.c_str());
    size_t paramCount = node->getPathParamCount();

    // Fast path: a static route (no allocations)
    if (paramCount == 0) {
      if (pathEnd == node->_path.size() && url.compare(0, pathEnd, node->_path) == 0) {
        resolvedResource.setMatchingNode(node);
        break;
      }
      continue;
    }

    params->resetPathParameters();
    bool match = true;
    // indices in input and pattern
    size_t inputIdx = 0, pathIdx = 0;

    for (size_t paramIdx = 0; match && paramIdx < paramCount; paramIdx += 1) {
      // Test static path before the parameter
      size_t paramPos = node->getParamIdx(paramIdx);
      size_t staticLength = paramPos - pathIdx;
      match = inputIdx + staticLength <= pathEnd &&
        url.compare(inputIdx, staticLength, node->_path, pathIdx, staticLength) == 0;
      inputIdx += staticLength;
      pathIdx += staticLength;

      // Extract parameter value (up to the next '/' of the path, or to the end of the path)
      if (match) {
        size_t paramEnd = url.find('/', inputIdx);
        if (paramEnd == std::string::npos || paramEnd > pathEnd) {
          paramEnd = pathEnd;
        }
        size_t paramLength = paramEnd - inputIdx;
        params->setPathParameter(paramIdx, urlDecode(url.substr(inputIdx, paramLength)));
        pathIdx += 1;
        inputIdx += paramLength;
      }
    }
    // Test static path after the parameter (up to pathEnd)
    if (match) {
      match = inputIdx <= pathEnd && pathIdx <= node->_path.size() &&
        url.compare(inputIdx, pathEnd - inputIdx, node->_path, pathIdx, std::string::npos) == 0;
    }

    if (match) {
      resolvedResource.setMatchingNode(node);
      HTTPS_LOGD("It's a match!");
      break;
    }
  } // resource node for loop

  // If the resource did not match, configure the default resource (it is a ResourceNode, so only for regular requests)
  if (!resolvedResource.didMatch() && _defaultNode != NULL && _defaultNode->_nodeType == nodeType) {
    params->resetPathParameters();
    resolvedResource.setMatchingNode(_defaultNode);
  }

  if (resolvedResource.didMatch()) {
    resolvedResource.setParams(params);
  }
}

void ResourceResolver::addMiddleware(const HTTPSMiddlewareFunction * mwFunction) {
  _middleware.push_back(mwFunction);
}

void ResourceResolver::removeMiddleware(const HTTPSMiddlewareFunction * mwFunction) {
  _middleware.erase(std::remove(_middleware.begin(), _middleware.end(), mwFunction), _middleware.end());
}

const std::vector<const HTTPSMiddlewareFunction*> & ResourceResolver::getMiddleware() {
  return _middleware;
}

void ResourceResolver::setDefaultNode(HTTPNode * defaultNode) {
  _defaultNode = defaultNode;
}

}
